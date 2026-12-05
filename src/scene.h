// Magic 8 Ball simulator — shared scene constants.
// All units are in "shell radii": the spherical shell has radius 1.0.
// The device rests with its flattened (window) face pointing up (+Y).
#pragma once

namespace m8b {
// --- shell ---
constexpr float kShellR     = 1.0f;    // spherical shell radius
constexpr float kCutY       = 0.86f;   // y of the flattened face plane (modest plateau)
constexpr float kCapR       = 0.51f;   // sqrt(1 - kCutY^2), flat-face disc radius
constexpr float kWindowR    = 0.26f;   // crystalline window radius
constexpr float kWindowY    = 0.92f;   // window plane — nearly flush with the sphere (bore edge at 0.9656)

// --- cylindrical capsule (holds the fluid + die) ---
constexpr float kCapsuleOuterR = 0.42f;
constexpr float kCapsuleInnerR = 0.40f;
constexpr float kCapsuleBotY   = -0.74f; // outer bottom of the capsule
constexpr float kFloorY        = -0.70f; // inner floor of the capsule
constexpr float kRimY          = 0.90f;  // top rim of the capsule wall (kept inside the sphere: sqrt(1-0.42^2)=0.9075)
// Fluid surface set so the docked die's lettering tops sit flush against the
// glass at rest (contact there squeezes the dye out — see die.frag). Ball is
// 127mm dia: 1.0 unit = 63.5mm.
constexpr float kFluidY        = 0.892f;

// --- the die (regular icosahedron) ---
constexpr float kDieR    = 0.37f;    // circumradius
constexpr float kDieEdge = 0.38904f; // edge length  = kDieR * 2 / sqrt(1+phi^2)
constexpr float kDieIn   = 0.29403f; // inradius     = kDieEdge * 0.755763

// --- physics tuning ---
constexpr float kGravity  = 3.0f;   // downward accel
constexpr float kBuoyancy = 3.42f;  // upward accel when fully submerged (~barely buoyant)
constexpr float kLinDrag  = 2.6f;   // viscous linear drag  (1/s)
constexpr float kAngDrag  = 2.0f;   // viscous angular drag (1/s)
constexpr float kRest     = 0.05f;  // restitution
constexpr float kFric     = 0.10f;  // contact friction
constexpr float kCenterK  = 3.0f;   // guiding force toward the capsule axis near the top
constexpr float kDockK    = 6.0f;   // face-docking torque gain
constexpr float kDockD    = 3.0f;   // face-docking angular damping
} // namespace m8b