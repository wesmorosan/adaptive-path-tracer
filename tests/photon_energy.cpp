// Build from the project root: c++ -std=c++17 -O2 tests/photon_energy.cpp -o photon_energy
// Run from the project root: ./photon_energy
#include "../src/caustics.hpp"
#include <iostream>
#include <stdexcept>

// A perfect planar mirror is exactly equivalent to the reflected area source. Its radiance at
// a Lambertian point is an independent two-dimensional area integral, so no reference renderer
// or second photon implementation is needed to check the photon normalization.
static double expectedMirror(rt::Vec p) {
    constexpr int n = 80;
    double sum = 0;
    for (int i = 0; i < n; ++i)
        for (int j = 0; j < n; ++j) {
            double lx = -1.3 + (i + 0.5) * 0.6 / n;
            double lz = -0.3 + (j + 0.5) * 0.6 / n;
            double d2 = (p.x - lx) * (p.x - lx) + 4 + (p.z - lz) * (p.z - lz);
            sum += 4 / (d2 * d2);  // cos at receiver * cos at emitter / distance^2
        }
    return 0.8 / rt::Pi * 20.0 * 0.36 / (n * n) * sum;
}
// A plane-parallel slab has an analytic radial mapping from the emitter plane to the
// receiver's hemisphere. Trace exactly two transmission events (higher internal reflections
// are outside the tested path class). The numerical integral is independent of ray tracing.
static double expectedGlass(rt::Vec p) {
    constexpr int n = 36;
    constexpr double eta = 1.5, slab = 0.4, air = 1.6;
    double sum = 0;
    for (int i = 0; i < n; ++i)
        for (int j = 0; j < n; ++j) {
            double lx = -0.3 + (i + 0.5) * 0.6 / n, lz = -0.3 + (j + 0.5) * 0.6 / n;
            double rho = std::hypot(p.x - lx, p.z - lz);
            double lo = 0, hi = rt::Pi * 0.5;
            for (int k = 0; k < 32; ++k) {
                double t = 0.5 * (lo + hi), tt = std::asin(std::sin(t) / eta);
                if (air * std::tan(t) + slab * std::tan(tt) < rho)
                    lo = t;
                else
                    hi = t;
            }
            double theta = 0.5 * (lo + hi), s = std::sin(theta), c = std::cos(theta);
            double ct = std::sqrt(1 - s * s / (eta * eta));
            double rs = (c - eta * ct) / (c + eta * ct), rp = (eta * c - ct) / (eta * c + ct);
            double trans = 1 - 0.5 * (rs * rs + rp * rp);
            double dr = air / (c * c) + slab * c / (eta * ct * ct * ct);
            sum += trans * trans * s * c / (rho * dr);  // cos(theta) d(omega)/dA
        }
    return 0.8 / rt::Pi * 20.0 * 0.36 / (n * n) * sum;
}
int main(int argc, char** argv) {
    using namespace rt;
    for (int fixture = 0; fixture < 2; ++fixture) {
        const char* name = fixture == 0 ? "virtual_light.scene" : "glass_slab.scene";
        World world((argc > 1 ? std::string(argv[1]) : "tests/fixtures") + "/" + name);
        int requiredDepth = fixture + 1;
        double measured = 0, target = 0;
        int queries = 0;
        for (uint64_t seed : {123u, 456u, 789u, 915u}) {
            CausticMap map;
            map.build(world, seed, 180000, 0.12f, 4);
            if (map.emitted != 180000 || map.pilotDeposits == 0 || map.productionDeposits == 0)
                throw std::runtime_error("Missing traced photon deposits");
            for (int x = 0; x < 4; ++x)
                for (int z = 0; z < 5; ++z) {
                    Ray down{{0.70 + 0.15 * x, 0.25, -0.4 + 0.2 * z}, {0, -1, 0}};
                    Hit h{};
                    if (!world.intersect(down, h) || world.mats[h.mat].kind != Kind::Diffuse)
                        throw std::runtime_error("Missing diffuse receiver");
                    if (map.gather(world, h, -down.d, requiredDepth - 1).active)
                        throw std::runtime_error("Depth partition failed");
                    auto g = map.gather(world, h, -down.d, requiredDepth);
                    if (!g.active) throw std::runtime_error("Pilot failed to detect a sampled specular path");
                    measured += g.radiance.x;
                    target += fixture == 0 ? expectedMirror(h.p) : expectedGlass(h.p);
                    ++queries;
                }
            map.build(world, seed, 0, 0.12f, 4);
            if (map.rays || map.emitted || map.productionDeposits) throw std::runtime_error("Reset failed");
        }
        std::cout << name << " receiver: " << queries << " samples of a pilot-selected gather, mean "
                  << measured / queries << ", independent quadrature " << target / queries
                  << ", relative difference " << (measured / target - 1) * 100 << "%\n";
        if (std::abs(measured / target - 1) > 0.075)
            throw std::runtime_error("Caustic flux outside tolerance");
    }
}
