#include "World/InteractionController.h"

#include <Urho3D/Graphics/Camera.h>
#include <Urho3D/Graphics/Viewport.h>
#include <Urho3D/IO/Log.h>
#include <Urho3D/Math/MathDefs.h>
#include <Urho3D/Scene/Node.h>
#include <Urho3D/Scene/Scene.h>

#include "Combat/Health.h"
#include "Combat/Weapon.h"
#include "Core/Tuning.h"
#include "Input/InputSource.h"
#include "Movement/PlayerController.h"
#include "Ui/StationMenu.h"
#include "World/AutoTurret.h"
#include "World/LaunchPad.h"
#include "World/Progression.h"
#include "World/Turret.h"
#include "World/WeaponDrop.h"
#include "World/WorldRegistry.h"

namespace Nr
{

InteractionController::InteractionController(Context* context)
    : Object(context)
{
}

void InteractionController::Start(Progression* progression)
{
    menu_ = MakeShared<StationMenu>(context_);
    if (menu_)
    {
        menu_->SetWeaponUnlockChecker([progression](const ea::string& name)
        {
            return progression ? progression->IsWeaponUnlocked(name) : true;
        });
        menu_->Start();
    }
}

void InteractionController::EnsureMenuUi()
{
    if (menu_)
        menu_->Start();
}

void InteractionController::Reset()
{
    if (menu_)
        menu_->Close();
    mountedTurret_.Reset();
    turretZoomed_ = false;
    zoomHold_ = 0.0f;
    previousUse_ = false;
    previousDismantle_ = false;
    menuOwnsInput_ = false;
    debugMenuOpened_ = false;
}

bool InteractionController::IsMenuOpen() const
{
    return menu_ && menu_->IsOpen();
}

bool InteractionController::HandleKeyDown(int key)
{
    if (menu_ && menu_->IsOpen())
    {
        menu_->HandleKeyDown(key);
        return true;
    }
    return false;
}

void InteractionController::ForceCloseMenu()
{
    if (!menu_)
        return;

    const bool wasOpen = menu_->IsOpen();
    menu_->Close();
    if (wasOpen || menuOwnsInput_)
    {
        menuOwnsInput_ = false;
        if (onSetMouseCaptured)
            onSetMouseCaptured(true);
    }
}

void InteractionController::CollectStationCandidates(Scene* scene,
    ea::vector<StationCandidate>& candidates) const
{
    candidates.clear();
    auto* registry = WorldRegistry::Get(scene);
    if (!registry)
        return;

    for (LoadoutStation* station : registry->GetLoadoutStations())
    {
        Node* node = station ? station->GetNode() : nullptr;
        if (!node || !station->IsPlayerInRange())
            continue;

        StationCandidate candidate;
        candidate.node_ = node;
        candidate.name_ = node->GetName();
        candidate.locked_ = station->IsLocked();
        candidates.push_back(candidate);
    }
}

void InteractionController::StationResupply(WeaponHolder* holder, Health* health, ArmorClass armor)
{
    if (holder)
        holder->RefillAmmo();
    if (health)
        health->AddHealing(health->GetMax());
    if (menu_)
        menu_->Refresh(holder, health, armor);
}

void InteractionController::MountTurret(Turret* turret, PlayerController* player,
    WeaponHolder* holder, Viewport* viewport)
{
    if (!turret || mountedTurret_ || !player)
        return;

    if (onTurretMounted)
        onTurretMounted();

    mountedTurret_ = turret;
    if (onSetPrompt)
        onSetPrompt("");
    player->SetFrozen(true);
    player->SetLook(turret->GetYaw(), turret->GetPitch());
    turretZoomed_ = false;
    zoomHold_ = 0.0f;
    if (holder)
        holder->SetTriggerHeld(false);

    if (viewport)
    {
        if (Camera* camera = turret->GetCamera())
            viewport->SetCamera(camera);
    }

    URHO3D_LOGINFO("Mounted a turret (E to climb out)");
}

void InteractionController::DismountTurret(PlayerController* player, Viewport* viewport,
    bool playerDown)
{
    if (!mountedTurret_)
        return;

    mountedTurret_->SetTrigger(false);
    mountedTurret_->SetZoom(false);
    mountedTurret_.Reset();
    turretZoomed_ = false;
    zoomHold_ = 0.0f;

    if (onTurretDismounted)
        onTurretDismounted();

    if (player)
    {
        player->SetFrozen(playerDown);

        if (viewport)
        {
            Node* cameraNode = player->GetNode()->GetChild("Camera", false);
            if (Camera* camera = cameraNode ? cameraNode->GetComponent<Camera>() : nullptr)
                viewport->SetCamera(camera);
        }
    }

    URHO3D_LOGINFO("Left the turret");
}

void InteractionController::Update(float timeStep, const InteractionContext& ctx)
{
    if (!ctx.input_ || !ctx.player_)
        return;

    const auto setPrompt = [&](const ea::string& text)
    {
        if (onSetPrompt)
            onSetPrompt(text);
    };
    const auto alert = [&](const ea::string& text)
    {
        if (onAlert && !text.empty())
            onAlert(text);
    };

    const InputState& state = ctx.input_->GetLastState();
    const bool usePressed = state.use_ && !previousUse_;
    const bool dismantlePressed = state.dismantle_ && !previousDismantle_;
    previousUse_ = state.use_;
    previousDismantle_ = state.dismantle_;

    // 1. Mounted in a manned turret: E dismounts, look & zoom drive the turret.
    if (mountedTurret_)
    {
        setPrompt("");

        mountedTurret_->SetLook(ctx.player_->GetYaw(), ctx.player_->GetPitch());
        mountedTurret_->SetTrigger(state.fire_ || ctx.debugTurret_);

        if (state.jetpack_ != turretZoomed_)
        {
            zoomHold_ += timeStep;
            if (zoomHold_ >= Tuning::TurretZoomDebounce)
            {
                turretZoomed_ = state.jetpack_;
                mountedTurret_->SetZoom(turretZoomed_);
                zoomHold_ = 0.0f;
            }
        }
        else
        {
            zoomHold_ = 0.0f;
        }

        if (usePressed)
            DismountTurret(ctx.player_, ctx.viewport_, ctx.playerDown_);
        return;
    }

    // 2. Player down: no interactions allowed.
    if (ctx.playerDown_)
    {
        setPrompt("");
        return;
    }

    // 3. Station menu open (human mode): refresh live health/weapons and handle close/apply.
    if (menu_ && !ctx.botMode_ && menu_->IsOpen())
    {
        setPrompt("");
        menu_->Refresh(ctx.holder_, ctx.health_, ctx.armor_);
    }
    else
    {
        auto* registry = WorldRegistry::Get(ctx.scene_);
        const ea::vector<WeaponDrop*> weaponDrops = registry
            ? registry->GetWeaponDrops()
            : ea::vector<WeaponDrop*>{};
        for (WeaponDrop* drop : weaponDrops)
        {
            if (!drop)
                continue;
            ea::string refillMsg;
            if (drop->TryAutoRefill(ctx.player_->GetNode(), refillMsg) && !refillMsg.empty())
                alert(refillMsg);
        }

        const Vector3& eyePosition = ctx.eyePosition_;
        const Vector3& eyeDirection = ctx.eyeDirection_;

        // Priority A: LoadoutStation
        bool handledStation = false;
        if (menu_)
        {
            ea::vector<StationCandidate> candidates;
            CollectStationCandidates(ctx.scene_, candidates);

            if (ctx.botMode_)
            {
                for (const StationCandidate& station : candidates)
                {
                    if (!station.locked_)
                    {
                        if (usePressed)
                            StationResupply(ctx.holder_, ctx.health_, ctx.armor_);
                        handledStation = true;
                        break;
                    }
                }
            }
            else
            {
                const StationCandidate* prompted = menu_->RefreshPrompt(candidates, eyePosition, eyeDirection);
                if (ctx.debugMenu_ && !debugMenuOpened_ && prompted)
                {
                    if (menu_->Open(*prompted, ctx.holder_, ctx.armor_))
                    {
                        if (onMenuOpened)
                            onMenuOpened();
                        StationResupply(ctx.holder_, ctx.health_, ctx.armor_);
                    }
                    debugMenuOpened_ = true;
                }
                if (prompted)
                {
                    handledStation = true;
                    setPrompt("");
                    if (usePressed)
                    {
                        if (menu_->Open(*prompted, ctx.holder_, ctx.armor_))
                        {
                            if (onMenuOpened)
                                onMenuOpened();
                            StationResupply(ctx.holder_, ctx.health_, ctx.armor_);
                        }
                        else
                        {
                            URHO3D_LOGINFO("Station '{}' is offline", prompted->name_.c_str());
                        }
                    }
                }
            }
        }

        // Priority B: Manned Turret
        if (!handledStation)
        {
            Turret* lookedTurret = nullptr;
            if (registry)
            {
                for (Turret* turret : registry->GetTurrets())
                {
                    if (turret && turret->InReach(eyePosition) && turret->IsLookedAt(eyePosition, eyeDirection))
                    {
                        lookedTurret = turret;
                        break;
                    }
                }
            }

            if (lookedTurret)
            {
                setPrompt("[E] Climb into the turret");
                if ((usePressed || ctx.debugTurret_) && ctx.player_->IsOnGround())
                    MountTurret(lookedTurret, ctx.player_, ctx.holder_, ctx.viewport_);
            }
            else
            {
                // Priority C: Physical AutoTurretSocket (friendly sockets only)
                AutoTurret* lookedSocket = nullptr;
                if (registry)
                {
                    for (AutoTurret* socket : registry->GetAutoTurrets())
                    {
                        if (socket && socket->GetFaction() == TurretFaction::Friendly
                            && socket->InReach(eyePosition) && socket->IsLookedAt(eyePosition, eyeDirection))
                        {
                            lookedSocket = socket;
                            break;
                        }
                    }
                }

                if (lookedSocket)
                {
                    if (ctx.progression_)
                        setPrompt(lookedSocket->GetPromptText(*ctx.progression_));
                    if (dismantlePressed && ctx.progression_ && lookedSocket->IsBuilt())
                    {
                        ea::string msg;
                        lookedSocket->TryDismantle(*ctx.progression_, msg);
                        alert(msg);
                    }
                    else if (usePressed && ctx.progression_)
                    {
                        ea::string msg;
                        lookedSocket->TryInteract(*ctx.progression_, msg);
                        alert(msg);
                    }
                }
                else
                {
                    // Priority D: Upgradeable LaunchPad
                    LaunchPad* lookedPad = nullptr;
                    if (registry)
                    {
                        for (LaunchPad* pad : registry->GetLaunchPads())
                        {
                            if (pad && pad->InReach(eyePosition) && pad->IsLookedAt(eyePosition, eyeDirection))
                            {
                                lookedPad = pad;
                                break;
                            }
                        }
                    }

                    if (lookedPad)
                    {
                        if (ctx.progression_)
                            setPrompt(lookedPad->GetPromptText(*ctx.progression_));
                        if (usePressed && ctx.progression_)
                        {
                            ea::string msg;
                            lookedPad->TryInteract(*ctx.progression_, msg);
                            alert(msg);
                        }
                    }
                    else
                    {
                        // Priority E: Dropped Weapon Crate (prefer swappable different-weapon crates over full matching ones)
                        WeaponDrop* bestSwappable = nullptr;
                        float bestSwappableDistSq = M_LARGE_VALUE;
                        WeaponDrop* bestNonFull = nullptr;
                        float bestNonFullDistSq = M_LARGE_VALUE;
                        WeaponDrop* bestFullFallback = nullptr;
                        float bestFullDistSq = M_LARGE_VALUE;
                        for (WeaponDrop* drop : weaponDrops)
                        {
                            Node* node = drop ? drop->GetNode() : nullptr;
                            if (!node || !drop->InReach(eyePosition) || !drop->IsLookedAt(eyePosition, eyeDirection))
                                continue;

                            bool isMatchingHeld = false;
                            bool isFull = false;
                            if (ctx.holder_)
                            {
                                const ea::string& dropName = drop->GetWeapon().name_;
                                for (unsigned slot = 0; slot < 2; ++slot)
                                {
                                    if (Weapon* held = ctx.holder_->GetWeapon(slot))
                                    {
                                        if (held->GetName() == dropName)
                                        {
                                            isMatchingHeld = true;
                                            const int maxAmmo = held->GetMaxAmmo();
                                            isFull = (maxAmmo <= 0 || held->GetAmmo() >= maxAmmo);
                                            break;
                                        }
                                    }
                                }
                            }

                            const float distSq = (node->GetWorldPosition() - eyePosition).LengthSquared();
                            if (!isMatchingHeld)
                            {
                                if (distSq < bestSwappableDistSq)
                                {
                                    bestSwappableDistSq = distSq;
                                    bestSwappable = drop;
                                }
                            }
                            else if (!isFull)
                            {
                                if (distSq < bestNonFullDistSq)
                                {
                                    bestNonFullDistSq = distSq;
                                    bestNonFull = drop;
                                }
                            }
                            else if (distSq < bestFullDistSq)
                            {
                                bestFullDistSq = distSq;
                                bestFullFallback = drop;
                            }
                        }

                        WeaponDrop* lookedDrop = bestSwappable ? bestSwappable
                            : (bestNonFull ? bestNonFull : bestFullFallback);

                        if (lookedDrop)
                        {
                            setPrompt(lookedDrop->GetPromptText(ctx.holder_));
                            if (usePressed)
                            {
                                ea::string msg;
                                lookedDrop->TryInteract(ctx.player_->GetNode(), msg);
                                alert(msg);
                            }
                        }
                        else
                        {
                            setPrompt("");
                        }
                    }
                }
            }
        }
    }

    if (!menu_ || ctx.botMode_)
        return;

    const bool menuOwnsInput = menu_->IsOpen();
    if (menuOwnsInput == menuOwnsInput_)
        return;

    menuOwnsInput_ = menuOwnsInput;
    ctx.input_->SetEnabled(!menuOwnsInput);
    if (onSetMouseCaptured)
        onSetMouseCaptured(!menuOwnsInput);

    if (menuOwnsInput)
    {
        if (onMenuOpened)
            onMenuOpened();
        URHO3D_LOGINFO("Station menu open at '{}'", menu_->GetStationName().c_str());
        return;
    }

    previousUse_ = true;

    Loadout chosen;
    if (menu_->TakeResult(chosen))
    {
        if (onApplyLoadout)
            onApplyLoadout(chosen);
    }
    else
    {
        URHO3D_LOGINFO("Station menu closed without a change");
    }
}

}
