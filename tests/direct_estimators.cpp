// From the project root: c++ -O3 -std=c++17 tests/direct_estimators.cpp -o direct-test
// Run: ./direct-test tests/scenes/direct_sphere.scene
#include "../src/integrator.hpp"
#include <array>
#include <iostream>

int main(int argc, char** argv) {
    if (argc != 2) {
        std::cerr << "Specify tests/scenes/direct_sphere.scene\n";
        return 2;
    }
    using namespace rt;
    World world(argv[1]);
    const Ray ray{{0, 0.4, 0}, {0, -1, 0}};
    // Projected solid angle of the on-axis spherical emitter = pi*R^2/d^2.
    // Lambertian outgoing radiance rho*Le*R^2/d^2 = .8 * 4 * .25 / 4 = .2.
    constexpr double truth = 0.2;
    constexpr int n = 40000, k = 6;
    for (auto mode : {DirectMode::PT, DirectMode::MIS, DirectMode::RIS, DirectMode::Spatial}) {
        double mean = 0, m2 = 0;
        TraceStats stats;
        RNG rng(97u + static_cast<unsigned>(mode)), donorRng(137u);
        for (int i = 0; i < n; ++i) {
            // Radius-3 ring around a probe on a flat floor. Only the center and
            // eight accessed neighbors require pools; each pool is fresh and independent.
            std::array<Donor, 49> film{};
            if (mode == DirectMode::Spatial) {
                for (auto xy : {std::array<int, 2>{3, 3},
                                {6, 3},
                                {5, 5},
                                {3, 6},
                                {1, 5},
                                {0, 3},
                                {1, 1},
                                {3, 0},
                                {5, 1}}) {
                    const double dx = (xy[0] - 3) * .008, dz = (xy[1] - 3) * .008;
                    film[7 * xy[1] + xy[0]] =
                        makeDonor(world, {{dx, 0.4, dz}, {0, -1, 0}}, donorRng, k, stats);
                }
            }
            const double value =
                tracePath(world, ray, rng, mode, 1, k, {film.data(), 7, 7, 3, 3}, nullptr, stats).x;
            const double d = value - mean;
            mean += d / (i + 1);
            m2 += d * (value - mean);
        }
        const double se = std::sqrt(m2 / (n * (n - 1.0)));
        std::cout << "mode " << int(mode) << ": " << mean << " +/- " << se << " (one SE)\n";
        if (!std::isfinite(mean) || std::abs(mean - truth) > std::max(.0008, 6 * se)) return 1;
        if (mode == DirectMode::Spatial && stats.merges != 4ULL * n) return 1;
    }
}
