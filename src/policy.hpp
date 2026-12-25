#pragma once
// Decides how to spend samples: which estimator each tile uses and how many samples each pixel receives.

#include "integrator.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <thread>
#include <vector>

namespace lab {
using namespace rt;

// Each sample has an independent stream keyed by purpose, pass, and pixel.
inline uint64_t mix(uint64_t a) {
    a += 0x9e3779b97f4a7c15ULL;
    a = (a ^ (a >> 30)) * 0xbf58476d1ce4e5b9ULL;
    a = (a ^ (a >> 27)) * 0x94d049bb133111ebULL;
    return a ^ (a >> 31);
}

// Independent random seed for every purpose, pass and pixel.
inline uint64_t stream(uint64_t seed, int domain, int pass, size_t pixel) {
    return mix(seed ^ mix((uint64_t(domain) << 32) + uint32_t(pass)) ^ mix(pixel));
}
// Two Sobol dimensions with an independent binary digital shift for each pixel.
inline std::array<double, 2> cameraJitter(uint32_t n, uint64_t shift) {
    uint32_t x = uint32_t(shift), y = uint32_t(shift >> 32), vx = 0x80000000u, vy = vx;
    for (uint32_t bits = n ^ (n >> 1); bits; bits >>= 1) {
        if (bits & 1) {
            x ^= vx;
            y ^= vy;
        }
        vx >>= 1;
        vy ^= vy >> 1;
    }
    return {(double(x) + .5) / 4294967296.0, (double(y) + .5) / 4294967296.0};
}
template <class F>
void parallelRows(int rows, int workers, F run) {
    workers = std::min(workers, rows);
    if (workers <= 1) {
        for (int y = 0; y < rows; ++y) run(y);
        return;
    }
    std::atomic<int> next(0);
    auto work = [&] {
        for (int y; (y = next.fetch_add(1, std::memory_order_relaxed)) < rows;) run(y);
    };
    std::vector<std::thread> team;
    for (int i = 1; i < workers; ++i) team.emplace_back(work);
    work();
    for (auto& t : team) t.join();
}

// Adds the counters of one thread to the total.
inline void addStats(TraceStats& a, const TraceStats& b) {
    a.pathRays += b.pathRays;
    a.shadowRays += b.shadowRays;
    a.candidates += b.candidates;
    a.merges += b.merges;
    a.gathers += b.gathers;
    a.photonSwaps += b.photonSwaps;
    a.primaryPhotonSwaps += b.primaryPhotonSwaps;
}

// Running mean and variance (Welford's method).
struct Moments {
    int count = 0;
    Vec mean{};
    double m2 = 0;
    void add(Vec x) {
        ++count;
        const Vec d = x - mean;
        mean += d / double(count);
        m2 += dot(d, x - mean) / 3;
    }
};
// The analytic cost model is deterministic. Fixed continuation work is common to
// all primary estimators. Donor generation is charged once per donor pixel.
inline double cost(const TraceStats& c, int trials) {
    return 2.0 + (c.pathRays + .85 * c.shadowRays + .11 * c.candidates + .12 * c.merges) / double(trials);
}
constexpr std::array<DirectMode, 3> arms{DirectMode::MIS, DirectMode::RIS, DirectMode::Spatial};

// Estimator and noise estimate of every tile.
struct Routing {
    int w, h, tile, cols, rows;
    std::vector<DirectMode> arm;
    std::vector<std::array<double, 3>> scores;
    std::vector<double> noise;
    explicit Routing(int width, int height, int edge, DirectMode initial)
        : w(width),
          h(height),
          tile(edge),
          cols((w + tile - 1) / tile),
          rows((h + tile - 1) / tile),
          arm(cols * rows, initial),
          scores(cols * rows),
          noise(cols * rows) {}
    int id(int x, int y) const { return y / tile * cols + x / tile; }
    bool needsDonor(int x, int y) const {
        for (int ty = std::max(y - 3, 0) / tile; ty <= std::min(y + 3, h - 1) / tile; ++ty)
            for (int tx = std::max(x - 3, 0) / tile; tx <= std::min(x + 3, w - 1) / tile; ++tx)
                if (arm[ty * cols + tx] == DirectMode::Spatial) return true;
        return false;
    }
    TraceStats fit(const World& world, uint64_t seed, int trials, int candidates, int threads, int depth) {
        // Four-by-four stratification within each routing tile, always on the same
        // surface across replications. The pilot estimates variance, not scene contrast.
        const int pw = cols * 4, ph = rows * 4;
        const size_t size = size_t(pw) * ph;
        std::vector<Ray> camera(size);
        std::vector<std::array<Moments, 3>> moments(size);
        std::vector<std::array<TraceStats, 3>> work(size);
        std::vector<Donor> donors(size);
        std::vector<Moments> full(size);
        std::vector<TraceStats> fullWork(size);
        for (int y = 0; y < ph; ++y)
            for (int x = 0; x < pw; ++x) {
                double fx = (x / 4) * tile + ((x % 4) + .5) * std::min(tile, w - (x / 4) * tile) / 4.0;
                double fy = (y / 4) * tile + ((y % 4) + .5) * std::min(tile, h - (y / 4) * tile) / 4.0;
                camera[y * pw + x] = world.cameraRay(fx, fy, w, h);
            }
        for (int trial = 0; trial < trials; ++trial) {
            parallelRows(ph, threads, [&](int y) {
                for (int x = 0; x < pw; ++x) {
                    const size_t i = size_t(y) * pw + x;
                    RNG rng(stream(seed, 11, trial, i));
                    donors[i] = makeDonor(world, camera[i], rng, candidates, work[i][2]);
                }
            });
            parallelRows(ph, threads, [&](int y) {
                for (int x = 0; x < pw; ++x) {
                    const size_t i = size_t(y) * pw + x;
                    if (trial < std::min(5, trials)) {
                        RNG rng(stream(seed, 17, trial, i));
                        full[i].add(tracePath(world, camera[i], rng, DirectMode::MIS, depth, candidates, {},
                                              nullptr, fullWork[i]));
                    }
                    for (int a = 0; a < 3; ++a) {
                        RNG rng(stream(seed, 12 + a, trial, i));
                        const DonorView view{donors.data(), pw, ph, x, y};
                        moments[i][a].add(tracePath(world, camera[i], rng, arms[a], 1, candidates, view,
                                                    nullptr, work[i][a]));
                    }
                }
            });
        }
        TraceStats total;
        for (int t = 0; t < cols * rows; ++t) {
            std::array<double, 3> var{}, localCost{};
            double fullVariance = 0;
            for (int oy = 0; oy < 4; ++oy)
                for (int ox = 0; ox < 4; ++ox) {
                    const int i = ((t / cols) * 4 + oy) * pw + (t % cols) * 4 + ox;
                    fullVariance += full[i].m2 / (full[i].count - 1);
                    addStats(total, fullWork[i]);
                    for (int a = 0; a < 3; ++a) {
                        var[a] += moments[i][a].m2 / (trials - 1);
                        localCost[a] += cost(work[i][a], trials);
                        addStats(total, work[i][a]);
                    }
                }
            const double pooled = (var[0] + var[1] + var[2]) / 3;
            const double continuation = std::max(0., fullVariance - var[0]);
            noise[t] = std::sqrt(std::max(0., fullVariance) / 16);
            int best = 0;
            for (int a = 0; a < 3; ++a) {
                // Pool 12% of the observed variance to avoid a decision driven
                // solely by zero hits on a rare emitter in a short pilot.
                scores[t][a] =
                    (.88 * var[a] + .12 * pooled + continuation + 1e-10) * localCost[a] / (16 * 16);
                if (scores[t][a] < .94 * scores[t][best]) best = a;
            }
            arm[t] = arms[best];
        }
        return total;
    }
    // Allocate work independently of production samples. Material silhouettes
    // and subpixel emissive edges get an explicit four-ray coverage probe.
    std::vector<double> allocation(const World& world, int threads) const {
        std::vector<double> weight(size_t(w) * h);
        double meanNoise = 0;
        for (double n : noise) meanNoise += n;
        meanNoise = std::max(1e-5, meanNoise / noise.size());
        parallelRows(h, threads, [&](int y) {
            for (int x = 0; x < w; ++x) {
                Vec colors[4]{};
                int materials[4]{};
                for (int j = 0; j < 4; ++j) {
                    Hit hit{};
                    const Ray ray = world.cameraRay(x + .25 + .5 * (j % 2), y + .25 + .5 * (j / 2), w, h);
                    materials[j] = world.intersect(ray, hit) ? hit.mat : -1;
                    if (materials[j] < 0)
                        colors[j] = world.sky;
                    else if (world.mats[hit.mat].kind == Kind::Emit)
                        colors[j] = world.mats[hit.mat].color;
                }
                Vec average = (colors[0] + colors[1] + colors[2] + colors[3]) * .25;
                double silhouette = 0, edgeVariance = 0;
                for (int j = 0; j < 4; ++j) {
                    if (materials[j] != materials[0]) silhouette = 1;
                    edgeVariance += length2(colors[j] - average) / 12;
                }
                const double tileNoise = std::min(noise[id(x, y)], 4 * meanNoise);
                // Square-root allocation is the equal-cost independent-pixel optimum.
                // A uniform floor protects rare paths that a sparse pilot can miss.
                weight[size_t(y) * w + x] =
                    .6 * meanNoise + tileNoise + .45 * meanNoise * silhouette + std::sqrt(edgeVariance);
            }
        });
        double lo = 0, hi = 20 / meanNoise;
        for (int iter = 0; iter < 24; ++iter) {
            const double mid = (lo + hi) * .5;
            double total = 0;
            for (double v : weight) total += std::clamp(mid * v, .52, 3.8);
            if (total < weight.size())
                lo = mid;
            else
                hi = mid;
        }
        for (double& v : weight) v = std::clamp(.5 * (lo + hi) * v, .52, 3.8);
        return weight;
    }
};
}  // namespace lab
