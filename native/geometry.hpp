#pragma once
#include "bw.h"
#include <glm/glm.hpp>
#include <array>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

namespace bw {
inline void require(bool ok, const char *message) {
    if (!ok) throw std::runtime_error(message);
}
inline glm::vec3 xyz(BwVec3 p) { return {p.x,p.y,p.z}; }
inline BwVec3 pack(glm::vec3 v) { return {v.x,v.y,v.z}; }
inline bool finite(glm::vec3 p) {
    return std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z);
}

struct Pixels {
    uint32_t width=0, height=0;
    std::vector<uint8_t> rgba;
};

struct Sampler {
    int s=10497, t=10497, min_filter=9987, mag_filter=9729;
};

struct Part {
    BwSurface surface{};
    uint32_t material=0;
    // Base colour, normal, packed metallic/roughness and emission in that order.
    std::array<int,4> maps{-1,-1,-1,-1};
    std::array<Sampler,4> samplers;
    float normal_scale=1;
    std::vector<BwVertex> vertices;
    std::vector<uint32_t> indices;
};
struct Geometry {
    std::vector<Part> parts;
    std::vector<Pixels> images;
    glm::vec3 low{1e30f}, high{-1e30f};
};

Geometry mesh(std::span<const BwVertex>,std::span<const uint32_t>,const BwSurface&);
Geometry load_glb(std::span<const uint8_t>,const std::string&);
}
