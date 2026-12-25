#pragma once
// Photon map for caustics: light that reached a diffuse surface through ideal reflection or refraction.

#include "world.hpp"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <unordered_map>
#include <vector>

namespace rt {

// Result of a density estimate at one surface point.
struct CausticGather {
    Vec radiance{};
    int pilotHits = 0;
    bool active = false;
};

// Only finite light -> consecutive ideal specular events -> first diffuse receiver.
// A separate shot stream determines whether a receiver uses the density estimate.
class CausticMap {
    struct Photon {
        Vec p, normal, incoming, flux;
        int material, deltaDepth;
    };
    struct Cell {
        int64_t x, y, z;
        bool operator==(const Cell& o) const { return x == o.x && y == o.y && z == o.z; }
    };
    struct CellHash {
        size_t operator()(const Cell& c) const {
            uint64_t h = uint64_t(c.x) * 0x9e3779b185ebca87ULL;
            h ^= uint64_t(c.y) * 0xc2b2ae3d27d4eb4fULL;
            h ^= uint64_t(c.z) * 0x165667b19e3779f9ULL;
            return size_t(h ^ (h >> 33));
        }
    };
    using Grid = std::unordered_map<Cell, std::vector<Photon>, CellHash>;
    Grid pilot, production;
    double invCell = 0;
    static constexpr int requiredPilot = 3;
    static constexpr double targetMix = 0.8;

    Cell cell(Vec p) const {
        return {int64_t(std::floor(p.x * invCell)), int64_t(std::floor(p.y * invCell)),
                int64_t(std::floor(p.z * invCell))};
    }
    struct Target {
        Vec center;
        double radius2;
    };
    struct Cone {
        Vec axis;
        double capHeight;
    };  // capHeight = 1 - cos(theta_max)

    // Cluster triangle meshes into at most eight guiding spheres. Even a loose bound only
    // changes efficiency: the cosine component retains full support over the emitting side.
    static std::vector<Target> targets(const World& world) {
        std::vector<int> ids;
        for (size_t i = 0; i < world.prims.size(); ++i)
            if (isDelta(world.mats[world.prims[i].mat].kind)) ids.push_back(int(i));
        std::vector<Target> out;
        if (ids.empty()) return out;
        auto split = [&](auto&& self, size_t a, size_t b, int levels) -> void {
            Vec lo = world.prims[ids[a]].bounds.lo, hi = world.prims[ids[a]].bounds.hi;
            for (size_t j = a + 1; j < b; ++j) {
                const auto& box = world.prims[ids[j]].bounds;
                lo = {std::min(lo.x, box.lo.x), std::min(lo.y, box.lo.y), std::min(lo.z, box.lo.z)};
                hi = {std::max(hi.x, box.hi.x), std::max(hi.y, box.hi.y), std::max(hi.z, box.hi.z)};
            }
            if (b - a == 1 || levels == 0) {
                out.push_back({(lo + hi) * 0.5, std::max(1e-20, length2(hi - lo) * 0.25)});
                return;
            }
            Vec extent = hi - lo;
            int axis = (extent.y > extent.x) ? 1 : 0;
            if (extent.z > extent[axis]) axis = 2;
            size_t mid = (a + b) / 2;
            auto less = [&](int i, int j) {
                const auto& x = world.prims[i].bounds;
                const auto& y = world.prims[j].bounds;
                return x.lo[axis] + x.hi[axis] < y.lo[axis] + y.hi[axis];
            };
            std::nth_element(ids.begin() + a, ids.begin() + mid, ids.begin() + b, less);
            self(self, a, mid, levels - 1);
            self(self, mid, b, levels - 1);
        };
        split(split, 0, ids.size(), 3);
        return out;
    }
    static Cone cone(Vec origin, const Target& t) {
        Vec axis = t.center - origin;
        double dist2 = length2(axis);
        if (dist2 <= t.radius2) return {{0, 1, 0}, 2.0};
        double sin2 = t.radius2 / dist2;
        return {axis / std::sqrt(dist2), sin2 / (1.0 + std::sqrt(1.0 - sin2))};
    }
    static Vec coneSample(const Cone& c, RNG& rng) {
        double h = c.capHeight * rng.uniform();
        double radial = std::sqrt(h * (2 - h)), phi = 2 * Pi * rng.uniform();
        Vec aux = std::abs(c.axis.x) < 0.8 ? Vec{1, 0, 0} : Vec{0, 1, 0};
        Vec tangent = normalize(cross(aux, c.axis));
        return c.axis * (1 - h) + tangent * (radial * std::cos(phi)) +
               cross(c.axis, tangent) * (radial * std::sin(phi));
    }
    static double conePdf(const Cone& c, Vec dir) {
        return dot(c.axis, dir) >= 1.0 - c.capHeight ? 1.0 / (2 * Pi * c.capHeight) : 0.0;
    }
    void shoot(const World& world, const std::vector<Target>& guide, uint64_t seed, int count, int maxDelta,
               Grid& grid, uint64_t& deposited) {
        RNG rng(seed);
        for (int i = 0; i < count; ++i) {
            int light = world.sampleLight(rng);
            const auto& prim = world.prims[light];
            SurfaceSample src = world.sampleSurface(light, rng);
            Vec dir;
            if (rng.uniform() < targetMix) {
                size_t choice = size_t(rng.uniform() * guide.size());
                dir = coneSample(cone(src.p, guide[choice]), rng);
            } else
                dir = cosineHemisphere(src.n, rng);
            double cosOut = dot(dir, src.n);
            if (cosOut <= 0) continue;
            double guidedPdf = 0;
            for (const Target& t : guide) guidedPdf += conePdf(cone(src.p, t), dir);
            double dirPdf = (1 - targetMix) * cosOut / Pi + targetMix * guidedPdf / guide.size();
            // Flux includes the joint PDF of selecting a light, an area point and a direction.
            // Normalize by *emission attempts* (including misses), never by absorbed photons.
            Vec flux =
                world.mats[prim.mat].color * (prim.area * cosOut / (world.lightPmf(light) * dirPdf * count));
            Hit source{};
            source.p = src.p;
            source.n = source.ng = src.n;
            source.front = true;
            Ray ray = spawn(source, dir);
            for (int deltas = 0; deltas <= maxDelta; ++deltas) {
                Hit h{};
                ++rays;
                if (!world.intersect(ray, h)) break;
                const auto& m = world.mats[h.mat];
                if (!isDelta(m.kind)) {
                    if (deltas > 0 && m.kind == Kind::Diffuse) {
                        Vec oriented = h.front ? h.ng : -h.ng;
                        grid[cell(h.p)].push_back({h.p, oriented, -ray.d, flux, h.mat, deltas});
                        ++deposited;
                    }
                    break;
                }
                if (deltas == maxDelta) break;
                Scatter s = sampleBSDF(m, h, -ray.d, rng, false);  // importance/flux transport
                if (!(s.pdf > 0)) break;
                flux *= s.weight;
                if (!(maxComp(flux) > 0)) break;
                ray = spawn(h, s.wi);
            }
        }
    }

public:
    uint64_t emitted = 0, rays = 0, pilotDeposits = 0, productionDeposits = 0;
    float radius = 0;
    void build(const World& world, uint64_t seed, int count, float searchRadius, int maxDelta) {
        pilot.clear();
        production.clear();
        emitted = rays = pilotDeposits = productionDeposits = 0;
        radius = searchRadius;
        if (count < 2 || !(radius > 0) || maxDelta < 1 || world.lights.empty()) return;
        auto guide = targets(world);
        if (guide.empty()) return;
        invCell = 0.5 / radius;
        int pilotCount = std::max(1, count / 5);
        emitted = count;
        shoot(world, guide, seed ^ 0x431d25bedbed6ac1ULL, pilotCount, maxDelta, pilot, pilotDeposits);
        shoot(world, guide, seed ^ 0xf4b913635ca19be9ULL, count - pilotCount, maxDelta, production,
              productionDeposits);
    }
    CausticGather gather(const World& world, const Hit& h, Vec wo, int maxDelta) const {
        CausticGather g{};
        if (maxDelta < 1 || pilot.empty() || world.mats[h.mat].kind != Kind::Diffuse || dot(h.n, wo) <= 0)
            return g;
        double r = radius, r2 = r * r;
        Cell first = cell(h.p - Vec(r)), last = cell(h.p + Vec(r));
        Vec normal = h.front ? h.ng : -h.ng;
        const bool smoothReceiver = dot(h.n, normal) < 1 - 1e-10;
        auto accumulate = [&](const Grid& grid, bool gate) {
            for (int64_t z = first.z; z <= last.z; ++z)
                for (int64_t y = first.y; y <= last.y; ++y)
                    for (int64_t x = first.x; x <= last.x; ++x) {
                        auto bucket = grid.find({x, y, z});
                        if (bucket == grid.end()) continue;
                        for (const auto& p : bucket->second) {
                            if (p.deltaDepth > maxDelta || p.material != h.mat) continue;
                            Vec d = p.p - h.p;
                            double d2 = length2(d), alignment = dot(p.normal, normal);
                            if (d2 >= r2 || alignment < 0.92) continue;
                            double geometricCos = dot(p.incoming, normal), shadingCos = dot(p.incoming, h.n);
                            if (geometricCos <= 0 || shadingCos <= 0) continue;
                            // Bound the offset between tangent planes. Curved neighboring points can
                            // differ in height; near-parallel disconnected sheets must remain distinct.
                            double height = std::abs(dot(d, normal));
                            if (height > r * (0.012 + 0.60 * std::sqrt(std::max(0.0, 2.0 - 2.0 * alignment))))
                                continue;
                            if (gate) {
                                if (++g.pilotHits >= requiredPilot) return;
                            } else {
                                // Normalized 2-D Epanechnikov kernel, evaluated on the receiver.
                                // Density already contains the geometric incident cosine. For smooth
                                // shading, convert the projected area to the camera BSDF convention.
                                double projectedArea = smoothReceiver ? shadingCos / geometricCos : 1.0;
                                g.radiance += p.flux * ((1 - d2 / r2) * projectedArea);
                            }
                        }
                    }
        };
        accumulate(pilot, true);
        if (g.pilotHits < requiredPilot) return g;
        g.active = true;
        accumulate(production, false);
        g.radiance *= albedo(world.mats[h.mat], h) * (2.0 / (Pi * Pi * r2));
        return g;
    }
};
}  // namespace rt
