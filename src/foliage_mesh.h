#pragma once
#include <string>
#include <vector>

namespace m1::plants {
enum Species { Pine, Oak, Birch, Bush, Palm, Cypress, Scrub, SpeciesCount };
constexpr int Slots = SpeciesCount * 2;
struct Vec {
    float x, y, z;
};
struct Vertex {
    Vec pos, normal, color;
    float tag, sway;
    float u = -1, v = -1; // Negative for untextured geometry, including external OBJ meshes.
};
using Mesh = std::vector<Vertex>;
Mesh MakeMesh(int slot);
Mesh MakeCutout(int slot, bool natural, int& distantVertices);
bool ReadObj(const std::string& path, Mesh& mesh);
const char* Name(int slot);
} // namespace m1::plants
