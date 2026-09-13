#include "Game.h"

#include <Urho3D/Engine/Engine.h>
#include <Urho3D/Graphics/Camera.h>
#include <Urho3D/Graphics/Graphics.h>
#include <Urho3D/Core/CoreEvents.h>
#include <Urho3D/Graphics/Octree.h>
#include <Urho3D/Graphics/Renderer.h>
#include <Urho3D/Input/Input.h>
#include <Urho3D/Input/InputEvents.h>
#include <Urho3D/IO/Log.h>
#include <Urho3D/Physics/KinematicCharacterController.h>
#include <Urho3D/Physics/PhysicsEvents.h>
#include <Urho3D/Physics/PhysicsWorld.h>

#include <Urho3D/Resource/Image.h>

#include "Core/MaterialLibrary.h"
#include "Input/InputSource.h"
#include "Movement/PlayerController.h"
#include "Test/Maneuvers.h"
#include "Test/MetricsRunner.h"
#include "Ui/DebugOverlay.h"

namespace Nr
{

Game::Game(Context* context, const GameOptions& options)
    : Object(context)
    , options_(options)
{
}

void Game::Start()
{
    // Game components must be registered before the scene is asked to create one; without this
    // CreateComponent logs "unknown component type" and hands back a null pointer.
    PlayerController::RegisterObject(context_);

    scene_ = MakeShared<Scene>(context_);
    // The Octree is what the renderer queries for visible drawables.
    scene_->CreateComponent<Octree>();
    PhysicsWorld* physics = scene_->CreateComponent<PhysicsWorld>();
    // Deterministic positions. With interpolation on, the node's transform is a smoothed value
    // between physics steps, which makes measuring the player's velocity from it impossible.
    physics->SetInterpolation(false);

    materials_ = MakeShared<MaterialLibrary>(context_);

    LoadLevel();
    CreatePlayer();

    // The input source decides how the player is driven: by the keyboard, or by a script when the
    // metrics harness or a self test is running.
    if (!options_.metricsPath_.empty())
    {
        scriptedInput_ = MakeShared<ScriptedInputSource>(context_);
        input_ = scriptedInput_;
    }
    else
    {
        input_ = MakeShared<LocalInputSource>(context_);
    }
    player_->SetInputSource(input_);

    if (!options_.metricsPath_.empty())
    {
        metrics_ = MakeShared<MetricsRunner>(context_);
        const ea::string header = Format("%s | jetpack %s | level %s", level_.name_.c_str(),
            options_.jetpackModel_ == JetpackModel::ViewDirected ? "ViewDirected" : "VerticalThrust",
            options_.level_.c_str());
        metrics_->Setup(player_, scriptedInput_, BuildSandboxManeuvers(), options_.metricsPath_, header);
        URHO3D_LOGINFO("Metrics mode: {} maneuvers will be replayed", BuildSandboxManeuvers().size());
    }

    SubscribeToEvent(E_UPDATE, URHO3D_HANDLER(Game, HandleUpdate));
    SubscribeToEvent(E_KEYDOWN, URHO3D_HANDLER(Game, HandleKeyDown));
    SubscribeToEvent(scene_->GetComponent<PhysicsWorld>(), E_PHYSICSPRESTEP,
        URHO3D_HANDLER(Game, HandlePhysicsPreStep));

    if (!options_.screenshotPath_.empty())
        SubscribeToEvent(E_ENDFRAME, URHO3D_HANDLER(Game, HandleEndFrame));

    // Headless runs have no graphics device, so no viewport, no overlay and no mouse capture.
    if (!options_.headless_)
    {
        auto* input = GetSubsystem<Input>();
        if (input)
            input->SetMouseMode(MM_RELATIVE);
    }

    URHO3D_LOGINFO("Game started: {} (headless {})", title_.c_str(), options_.headless_);
}

void Game::LoadLevel()
{
    if (!level_.Load(context_, options_.level_))
    {
        URHO3D_LOGERROR("Could not load level '{}'", options_.level_.c_str());
        Quit();
        return;
    }

    BuildLevel(context_, scene_, level_, *materials_);
    title_ = level_.name_;
}

void Game::CreatePlayer()
{
    Node* node = scene_->CreateChild("Player");
    const Vector3 spawn = options_.hasSpawnOverride_ ? options_.spawnOverride_ : level_.spawnPosition_;
    const float spawnYaw = options_.hasSpawnOverride_ ? options_.spawnYawOverride_ : level_.spawnYaw_;
    node->SetPosition(spawn);

    // The controller must exist before the PlayerController looks for it, because Start() order is
    // not something to rely on.
    node->CreateComponent<KinematicCharacterController>();
    player_ = node->CreateComponent<PlayerController>();
    player_->SetJetpackModel(options_.jetpackModel_);
    if (options_.hasSpawnOverride_)
        player_->WarpTo(spawn, spawnYaw);
}

void Game::CreateViewport()
{
    auto* renderer = GetSubsystem<Renderer>();
    if (!renderer || !player_)
        return;

    Node* cameraNode = player_->GetNode()->GetChild("Camera", false);
    if (!cameraNode)
        return;

    Camera* camera = cameraNode->GetComponent<Camera>();
    if (!camera)
        return;

    camera->SetFarClip(2500.0f);
    camera->SetFov(78.0f);

    SharedPtr<Viewport> viewport = MakeShared<Viewport>(context_, scene_, camera);
    renderer->SetViewport(0, viewport);
    viewportCreated_ = true;
}

void Game::CreateOverlay()
{
    overlay_ = MakeShared<DebugOverlay>(context_);
    overlay_->Start();
    overlayCreated_ = true;
}

void Game::HandleUpdate(StringHash eventType, VariantMap& eventData)
{
    using namespace Update;
    const float timeStep = eventData[P_TIMESTEP].GetFloat();

    // Replay the metrics maneuvers as fast as the machine allows. The engine's own physics update
    // still runs each frame with the real timestep, so this only adds steps; every fixed step is
    // still 1/60 s, which is what keeps recorded numbers comparable between fast and slow runs.
    if (options_.fastForward_ > 0 && metrics_ && !metrics_->IsFinished())
    {
        if (auto* physics = scene_->GetComponent<PhysicsWorld>())
        {
            for (int i = 0; i < options_.fastForward_ && !metrics_->IsFinished(); ++i)
                physics->Update(1.0f / 60.0f);
        }
    }

    if (options_.headless_)
        return;

    // The camera only exists once the player component has initialised, which happens on its first
    // update — so the viewport is created here rather than in Start().
    if (!viewportCreated_ && player_ && player_->IsInitialized())
        CreateViewport();

    if (!overlayCreated_ && viewportCreated_)
        CreateOverlay();

    if (overlay_ && player_)
    {
        const ea::string header = Format("%s  [%s]", title_.c_str(),
            player_->GetJetpackModel() == JetpackModel::ViewDirected ? "view-directed" : "vertical");
        overlay_->Refresh(*player_, header, timeStep);
    }
}

void Game::HandlePhysicsPreStep(StringHash eventType, VariantMap& eventData)
{
    using namespace PhysicsPreStep;

    if (!metrics_)
        return;

    if (!metricsStarted_)
    {
        if (!player_ || !player_->IsInitialized())
            return;
        metrics_->Begin();
        metricsStarted_ = true;
        return;
    }

    if (metrics_->IsFinished())
    {
        if (!metricsReported_)
        {
            metrics_->WriteReport();
            metricsReported_ = true;
            Quit();
        }
        return;
    }

    metrics_->Step(eventData[P_TIMESTEP].GetFloat());
}

void Game::HandleKeyDown(StringHash eventType, VariantMap& eventData)
{
    using namespace KeyDown;

    const int key = eventData[P_KEY].GetInt();
    auto* input = GetSubsystem<Input>();

    if (key == KEY_ESCAPE && input)
    {
        const bool visible = input->IsMouseVisible();
        input->SetMouseMode(visible ? MM_RELATIVE : MM_FREE);
    }
    else if (key == KEY_R)
    {
        ResetToSpawn();
    }
    else if (key == KEY_F1 && overlay_)
    {
        overlay_->Toggle();
    }
}

void Game::HandleEndFrame(StringHash eventType, VariantMap& eventData)
{
    if (screenshotTaken_)
        return;

    if (++frameCount_ < static_cast<unsigned>(options_.screenshotFrames_))
        return;

    auto* graphics = GetSubsystem<Graphics>();
    if (!graphics)
    {
        screenshotTaken_ = true;
        Quit();
        return;
    }

    Image image(context_);
    if (graphics->TakeScreenShot(image) && image.SavePNG(options_.screenshotPath_))
        URHO3D_LOGINFO("Screenshot written to {}", options_.screenshotPath_.c_str());
    else
        URHO3D_LOGERROR("Could not write the screenshot to {}", options_.screenshotPath_.c_str());

    screenshotTaken_ = true;
    Quit();
}

void Game::ResetToSpawn()
{
    if (player_)
        player_->WarpTo(level_.spawnPosition_, level_.spawnYaw_);
    URHO3D_LOGINFO("Reset to spawn");
}

void Game::Quit()
{
    auto* engine = GetSubsystem<Engine>();
    if (engine)
        engine->Exit();
}

}
