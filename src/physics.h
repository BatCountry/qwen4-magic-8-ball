#pragma once
#include "geom.h"
#include <random>

struct Quat { float x, y, z, w; };

// 6-DOF rigid body for the icosahedral die in a viscous fluid.
struct DieBody {
    Vec3 p{0, -0.35f, 0}; // center
    Vec3 v{0, 0, 0};
    Vec3 wv{0, 0, 0};     // angular velocity (world)
    Quat q{0, 0, 0, 1};
    float wave = 0.0f;    // agitation energy 0..1 (drives fluid waves + jitter)
    int settledFace = -1; // face index pressed against the window, -1 otherwise
    float dockAng = 1e9f; // angle to the fully-docked pose (normal+yaw aligned)

    std::mt19937 rng{std::random_device{}()};

    void reset();
    void shake();
    void step(float dt, const Icosahedron& ico);
    // Debug: snap to the exact docked pose for `face` (normal +Y, lettering
    // up toward -Z, resting at the window). Used by M8B_FACE=<n>.
    void forceDock(int face, const Icosahedron& ico);
};