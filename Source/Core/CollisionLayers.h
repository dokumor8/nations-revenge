//
// Collision layers. The player sits on its own layer so that its own capsule is never the first
// thing its shots or its ground probe hit.
//
#pragma once

namespace Nr
{

namespace Layer
{
inline constexpr unsigned World = 1u << 0;    ///< Ground, structures, props.
inline constexpr unsigned Player = 1u << 1;   ///< The player's kinematic character controller.
inline constexpr unsigned Enemy = 1u << 2;    ///< Enemy bodies and capsules.
inline constexpr unsigned Trigger = 1u << 3;  ///< Volumes that do not block movement.
inline constexpr unsigned Projectile = 1u << 4;
}

}
