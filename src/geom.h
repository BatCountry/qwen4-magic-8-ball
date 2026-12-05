#pragma once
#include <vector>
#include <string>
#include "types.h" // Vec3, MeshCPU — backend-neutral; no Vulkan dependency here
#include "scene.h"

struct Icosahedron {
    std::vector<Vec3> v; // 12 vertices, local space (die-centered)
    struct Face {
        int a, b, c;      // vertex indices
        float n[3];       // outward normal
        float up[3];      // text-up tangent (perpendicular to n)
    };
    std::vector<Face> f; // 20 faces
    float edge = 0;
};

Icosahedron makeIcosahedron(float r);

struct DieBuild {
    MeshCPU mesh;
    MeshCPU text;          // extruded answer lettering (local die space)
    MeshCPU decal;         // south-pole "8" patch (UVs into atlas cell 20)
    Icosahedron ico;
    std::vector<unsigned char> atlas; // RGBA8, mip levels appended
    int aw = 0, ah = 0, amips = 0;
};

// Bakes the 20 answers onto the icosahedron faces (stb_truetype) and builds
// the die mesh with per-face UVs into the atlas.
DieBuild buildDie(const std::vector<std::string>& answers, const std::string& fontPath);

MeshCPU buildShell();        // spherical shell with flattened face + window bore
MeshCPU buildCapsuleSolid(); // capsule floor, outer bottom, top rim (opaque parts)
MeshCPU buildFluidVolume();  // fluid body (cylinder side)
MeshCPU buildGlass();        // capsule wall + crystalline window