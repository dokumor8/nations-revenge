#include "Test/Maneuvers.h"

namespace Nr
{

namespace
{

InputState Intent(float forward, float right = 0.0f, bool ski = false, bool jetpack = false, bool jump = false)
{
    InputState state;
    state.moveForward_ = forward;
    state.moveRight_ = right;
    state.ski_ = ski;
    state.jetpack_ = jetpack;
    state.jump_ = jump;
    return state;
}

}

ea::vector<Maneuver> BuildSandboxManeuvers()
{
    ea::vector<Maneuver> maneuvers;

    // Flat ground, walking: the baseline the whole model is scaled against.
    maneuvers.push_back(Maneuver{
        "walk_straight",
        "Steady-state walking speed on flat ground",
        Vector3(0.0f, 0.4f, -250.0f), 0.0f,
        { InputPhase{ 6.0f, Intent(1.0f) } },
        6.0f });


    // Flat ground, skiing: must NOT be a speed source, or slopes stop mattering.
    maneuvers.push_back(Maneuver{
        "ski_straight",
        "Flat-ground skiing from walking pace: does it hold what it had?",
        Vector3(0.0f, 0.4f, -250.0f), 0.0f,
        { InputPhase{ 8.0f, Intent(1.0f, 0.0f, true) } },
        8.0f, 0.6f, Vector3(0.0f, 0.0f, 7.0f), 0.5f });

    // The downhill into the valley and back out: the core of the movement pillar.
    maneuvers.push_back(Maneuver{
        "ski_downhill",
        "Speed gained down the slope and whether the valley returns it",
        Vector3(0.0f, 0.4f, -80.0f), 0.0f,
        { InputPhase{ 10.0f, Intent(1.0f, 0.0f, true) } },
        10.0f, 0.6f, Vector3(0.0f, 0.0f, 7.0f), 0.5f });

    // Off the lip: momentum, launch angle and landing distance in one number.
    maneuvers.push_back(Maneuver{
        "launch",
        "Downhill into the launch ramp: peak height and distance flown",
        Vector3(0.0f, 0.4f, -80.0f), 0.0f,
        { InputPhase{ 17.0f, Intent(1.0f, 0.0f, true) } },
        17.0f, 0.6f, Vector3(0.0f, 0.0f, 7.0f), 0.05f, 11.0f });

    // Straight up: how much height a full energy bar buys.
    maneuvers.push_back(Maneuver{
        "jetpack_climb",
        "Vertical gain from a full energy bar, then the fall",
        Vector3(-80.0f, 0.4f, -160.0f), 0.0f,
        { InputPhase{ 4.0f, Intent(0.0f, 0.0f, false, true) }, InputPhase{ 4.0f, Intent(0.0f) } },
        8.0f });

    // The Tribes silhouette: thrust while moving, then glide.
    maneuvers.push_back(Maneuver{
        "jetpack_arc",
        "Thrust while moving forward, then glide: distance covered and height reached",
        Vector3(-80.0f, 0.4f, -220.0f), 0.0f,
        { InputPhase{ 3.0f, Intent(1.0f, 0.0f, false, true) }, InputPhase{ 5.0f, Intent(1.0f) } },
        8.0f });

    // Land at speed while skiing. This is the reported feel bug: reaching the ground must not
    // throw away the momentum the whole run was spent building.
    maneuvers.push_back(Maneuver{
        "land_skiing",
        "Drop onto flat ground at 25 m/s with ski held: how much speed survives the landing",
        Vector3(0.0f, 40.0f, -250.0f), 0.0f,
        { InputPhase{ 5.0f, Intent(1.0f, 0.0f, true) } },
        5.0f, 0.6f, Vector3(0.0f, 0.0f, 25.0f), 0.1f });

    // Straight down one wall of the basin, from a standing start.
    maneuvers.push_back(Maneuver{
        "bowl_dive",
        "Standing start at the basin rim: speed a clean 24-degree wall generates",
        Vector3(50.0f, 1.0f, -150.0f), 90.0f,
        { InputPhase{ 6.0f, Intent(1.0f, 0.0f, true) } },
        6.0f });

    // Across the basin and up the far wall. If the speed when it comes back up matches the speed it
    // went in with, the bowl conserves energy and pumping it with the jetpack will build speed.
    maneuvers.push_back(Maneuver{
        "bowl_traverse",
        "Enter the basin at 25 m/s, cross it, climb the far wall: the speed it returns is what "
        "makes pumping work",
        Vector3(50.0f, 0.5f, -150.0f), 90.0f,
        { InputPhase{ 6.0f, Intent(1.0f, 0.0f, true) } },
        // Ends as the player crests the far rim, before the launch off the lip turns this into a
        // measurement of falling.
        5.6f, 1.0f, Vector3(25.0f, 0.0f, 0.0f), 0.2f });

    // The reported feel bug, as a test: fall straight down onto a steep face with ski held and no
    // input at all, so the only possible source of speed is the slope redirecting the fall.
    maneuvers.push_back(Maneuver{
        "slope_landing",
        "Fall 38 m straight onto a steep pipe wall, ski held, no input: the fall must become speed",
        Vector3(51.0f, 30.0f, -60.0f), 90.0f,
        { InputPhase{ 4.0f, Intent(0.0f, 0.0f, true) } },
        4.0f, 0.2f, Vector3::ZERO, 0.1f });


    // The half-pipe: narrower, steeper and more curved than the basin, so the transition matters
    // more than the slope.
    maneuvers.push_back(Maneuver{
        "pipe_traverse",
        "Drop into the half-pipe at 20 m/s and climb the far wall: retention through a steep pipe",
        Vector3(46.0f, 1.0f, -60.0f), 90.0f,
        { InputPhase{ 6.0f, Intent(1.0f, 0.0f, true) } },
        6.0f, 1.0f, Vector3(20.0f, 0.0f, 0.0f), 0.0167f });

    // The cost of altitude: free-fall, then burn the whole tank trying to stop. With acceleration
    // based thrust this should only just arrest the fall, which is the intended asymmetry.
    maneuvers.push_back(Maneuver{
        "jetpack_arrest",
        "Free-fall for 1.9 s, then hold the jetpack: how much of the fall one tank can cancel",
        Vector3(-80.0f, 60.0f, -160.0f), 0.0f,
        { InputPhase{ 1.9f, Intent(0.0f) },
          InputPhase{ 4.0f, Intent(0.0f, 0.0f, false, true) } },
        6.0f, 0.2f, Vector3::ZERO, 0.2f });

    // Land on the half-pipe's steepest skiable section (about 69 degrees) and see whether the
    // character follows the face or is thrown off it. Traced every frame around the impact.
    maneuvers.push_back(Maneuver{
        "land_steep",
        "Drop 56 m onto a 69-degree face: follow it, or bounce off it?",
        Vector3(121.0f, 40.0f, -60.0f), 90.0f,
        { InputPhase{ 3.5f, Intent(0.0f, 0.0f, true) } },
        3.5f, 0.2f, Vector3::ZERO, 0.0167f, 1.8f });

    // The reported launch: climb on the jetpack, stall, then start skiing as the character settles
    // back down. The remembered fall used to fire the landing redirect here.
    maneuvers.push_back(Maneuver{
        "stall_then_ski",
        "Jetpack up a wall, stall, then ski on contact: must not launch with a remembered fall",
        Vector3(55.0f, -24.0f, -60.0f), 90.0f,
        { InputPhase{ 2.0f, Intent(1.0f, 0.0f, false, true) },
          InputPhase{ 3.0f, Intent(0.0f) },
          InputPhase{ 3.0f, Intent(0.0f, 0.0f, true) } },
        8.0f, 0.4f, Vector3::ZERO, 0.05f, 4.0f });

    // Walk into the pipe's near-vertical end. The walking limit has to apply here too.
    maneuvers.push_back(Maneuver{
        "walk_steep",
        "Walk into the pipe's near-vertical end: does the walking limit hold?",
        Vector3(124.2f, -5.0f, -60.0f), 90.0f,
        { InputPhase{ 3.0f, Intent(1.0f) } },
        3.0f, 0.4f, Vector3::ZERO, 0.1f });

    // Fly against the pipe's near-vertical end with the jetpack held: does the speed stay real?
    maneuvers.push_back(Maneuver{
        "wall_fly",
        "Jetpack into the pipe's steep end for 3 s: does horizontal speed stay believable?",
        Vector3(110.0f, -30.0f, -60.0f), 90.0f,
        { InputPhase{ 3.0f, Intent(1.0f, 0.0f, false, true) } },
        3.0f, 0.4f, Vector3(18.0f, 0.0f, 0.0f), 0.05f });

    // Ski into the half-pipe's steep wall: climb it and launch, or stick to it.
    maneuvers.push_back(Maneuver{
        "wall_grind",
        "30 m/s into the half-pipe's steep wall: does the character climb it or stick?",
        Vector3(85.0f, -39.0f, -60.0f), 90.0f,
        { InputPhase{ 3.0f, Intent(0.0f, 0.0f, true) } },
        3.0f, 0.6f, Vector3(30.0f, 0.0f, 0.0f), 0.05f });

    // The reported sequence: land on flat ground while skiing, then release ski and walk. The
    // complaint is that the character drops when the ski is released, as if it had been hovering.
    maneuvers.push_back(Maneuver{
        "land_then_walk",
        "Land skiing on a slope, then walk: does releasing ski drop the character?",
        Vector3(100.0f, 30.0f, -150.0f), 0.0f,
        { InputPhase{ 1.4f, Intent(0.0f) },
          InputPhase{ 2.5f, Intent(0.0f, 0.0f, true) },
          InputPhase{ 2.5f, Intent(1.0f) } },
        6.4f, 0.3f, Vector3::ZERO, 0.0167f, 1.3f });

    // A plain jump, for comparison with the jetpack's ascent.
    maneuvers.push_back(Maneuver{
        "jump_still",
        "Standing jump height",
        Vector3(0.0f, 0.4f, -200.0f), 0.0f,
        { InputPhase{ 0.15f, Intent(0.0f, 0.0f, false, false, true) }, InputPhase{ 2.5f, Intent(0.0f) } },
        2.65f });

    // The disc jump: the blast must launch the character. The shot goes straight down at the feet
    // with no input at all held, so the only thing that can put the character in the air is the
    // knockback. Peak height is the number to watch; jump_still is the same measurement for a jump.
    maneuvers.push_back(Maneuver{
        "disc_jump",
        "Fire a spinfusor at the ground under the player: the blast must launch the character",
        Vector3(0.0f, 0.4f, -200.0f), 0.0f,
        { InputPhase{ 3.5f, Intent(0.0f) } },
        3.5f, 0.6f, Vector3::ZERO, 0.1f, 0.0f,
        0.1f, Vector3(0.0f, -1.0f, 0.0f) });

    // Jetpack liftoff while skiing down a slope: must break slope stick cleanly and climb.
    maneuvers.push_back(Maneuver{
        "ski_jetpack_liftoff",
        "Ski down the slope then engage jetpack while still holding ski: must lift off cleanly",
        Vector3(0.0f, 0.4f, -80.0f), 0.0f,
        { InputPhase{ 4.0f, Intent(1.0f, 0.0f, true) },
          InputPhase{ 2.5f, Intent(1.0f, 0.0f, true, true) } },
        6.5f, 0.6f, Vector3(0.0f, 0.0f, 7.0f), 0.1f, 3.8f });

    // Zero-fuel hop: burn fuel to 0, land, release & tap jetpack on the ground for a small hop.
    maneuvers.push_back(Maneuver{
        "zero_fuel_hop",
        "Burn jetpack tank to zero, land, release and press jetpack on ground: small hop without flying",
        Vector3(-80.0f, 0.4f, -160.0f), 0.0f,
        { InputPhase{ 3.0f, Intent(0.0f, 0.0f, false, true) },
          InputPhase{ 0.95f, Intent(0.0f) },
          InputPhase{ 6.51f, Intent(0.0f, 0.0f, false, true) },
          InputPhase{ 0.04f, Intent(0.0f) },
          InputPhase{ 0.05f, Intent(0.0f, 0.0f, false, true) },
          InputPhase{ 1.1f, Intent(0.0f) } },
        11.65f, 0.6f, Vector3::ZERO, 0.05f, 10.4f,
        -1.0f, Vector3(0.0f, -1.0f, 0.0f), 10.48f });

    // Weak ground ski steering: hold right steer at 25 m/s on flat ground; heading barely carves.
    maneuvers.push_back(Maneuver{
        "ski_carve_weak",
        "Ski at 25 m/s on flat ground holding right steer: lateral displacement stays small (0.4 deg/s)",
        Vector3(0.0f, 0.4f, -250.0f), 0.0f,
        { InputPhase{ 4.0f, Intent(0.0f, 1.0f, true) } },
        4.0f, 0.6f, Vector3(0.0f, 0.0f, 25.0f), 0.5f });

    return maneuvers;
}

}
