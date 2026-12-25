#pragma once
// Path tracing with three interchangeable estimators for direct light: multiple importance sampling (MIS),
// resampling at the shading point (RIS), and resampling with spatial reuse between neighboring pixels.

#include "world.hpp"
#include "caustics.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace rt {

enum class DirectMode { PT, MIS, RIS, Spatial };

// Counters for rays and resampling work, reported next to every render.
struct TraceStats {
    uint64_t pathRays = 0, shadowRays = 0, candidates = 0, merges = 0;
    uint64_t gathers = 0, photonSwaps = 0, primaryPhotonSwaps = 0;
};

// A specific point on a specific one-sided area emitter. Keeping the original
// surface position allows the very same sample to be evaluated at a new pixel.
struct LightPoint {
    int prim = -1;
    SurfaceSample surface{};
};

// The light sample that survived resampling.
struct Reservoir {
    LightPoint chosen{};
    double weight = 0;     // emitted estimator is weight * visible integrand
    int multiplicity = 0;  // number of original candidate draws represented
};

// A reservoir with the surface it was built for, so that neighbors can judge whether to use it.
struct Donor {
    Reservoir reservoir{};
    Vec p{}, n{};
    int mat = -1;
};

// The donors of a whole image, seen from pixel (x, y).
struct DonorView {
    const Donor* data = nullptr;
    int width = 0, height = 0, x = 0, y = 0;
};

namespace di {

// Contribution and densities of one light sample at one receiver.
struct Evaluation {
    Vec rgb{};  // BSDF * Le * cos(receiver) * cos(light) / distance^2
    double areaPdf = 0;
    double target = 0;
    double solidPdf = 0;
    double bsdfPdf = 0;
};

// Picks an emitter from the light table, then a point on it.
inline LightPoint sampleLightPoint(const World& world, RNG& rng) {
    const int prim = world.sampleLight(rng);
    if (prim < 0) return {};
    return {prim, world.sampleSurface(prim, rng)};
}

// Evaluates a light sample without testing visibility.
inline Evaluation evaluate(const World& world, const Hit& hit, Vec wo, const LightPoint& point,
                           bool mis = false) {
    Evaluation e;
    if (point.prim < 0) return e;
    const auto& light = world.prims[point.prim];
    e.areaPdf = world.lightPmf(point.prim) / light.area;
    // Strictly positive target wherever q>0, even for samples backfacing or
    // below the horizon at a *donor*. Such a point can contribute at a receiver.
    e.target = 0.001 * e.areaPdf;
    const Vec delta = point.surface.p - hit.p;
    const double r2 = length2(delta);
    if (r2 <= 0) return e;
    const Vec wi = delta / std::sqrt(r2);
    const double cosLight = dot(point.surface.n, -wi);
    const double cosSurface = dot(hit.n, wi);
    if (cosLight <= 0 || cosSurface <= 0) return e;
    const auto& mat = world.mats[hit.mat];
    const Vec f = eval(mat, hit, wo, wi);
    e.rgb = f * world.mats[light.mat].color * (cosSurface * cosLight / r2);
    e.target += std::max(0., lum(e.rgb));
    if (mis) {
        e.solidPdf = e.areaPdf * r2 / cosLight;
        e.bsdfPdf = pdf(mat, hit, wo, wi);
    }
    return e;
}

// Traces a shadow ray to the light sample.
inline bool visible(const World& world, const Hit& hit, const LightPoint& point, TraceStats& stats) {
    // Both endpoints of the segment must refer to the same sampled point even
    // after moving its origin off the receiver.
    Ray ray = spawn(hit, normalize(point.surface.p - hit.p));
    const Vec delta = point.surface.p - ray.o;
    const double dist = length(delta);
    if (dist <= 0) return false;
    ray.d = delta / dist;
    ++stats.shadowRays;
    return !world.occluded(ray, dist * (1.0 - 1e-8));
}

// Power heuristic with exponent 2 (Veach 1997).
inline double powerHeuristic(double a, double b) {
    if (!(a > 0)) return 0;
    const double ratio = b / a;
    return 1.0 / (1.0 + ratio * ratio);
}

// Density with which light sampling would have found this emitter, measured in solid angle.
inline double lightSolidAnglePdf(const World& world, Vec from, const Hit& emitter) {
    const Vec delta = emitter.p - from;
    const double r2 = length2(delta);
    if (r2 == 0) return 0;
    const double cosine = dot(emitter.ng, -delta / std::sqrt(r2));
    return cosine > 0 ? world.lightPmf(emitter.prim) * r2 / (world.prims[emitter.prim].area * cosine) : 0;
}

// Light-sampling half of MIS. tracePath adds the half that finds emitters by scattering.
inline Vec directMIS(const World& world, const Hit& hit, Vec wo, RNG& rng, TraceStats& stats) {
    const auto point = sampleLightPoint(world, rng);
    if (point.prim < 0) return {};
    ++stats.candidates;
    const auto e = evaluate(world, hit, wo, point, true);
    if (maxComp(e.rgb) <= 0 || !visible(world, hit, point, stats)) return {};
    return e.rgb * (powerHeuristic(e.solidPdf, e.bsdfPdf) / e.areaPdf);
}

// Streaming weighted reservoir sampling. The selected candidate's exact
// destination evaluation is retained for final normalization (including reuse).
struct Stream {
    Reservoir result{};
    Evaluation chosen{};
    double sum = 0;

    void consider(const LightPoint& z, const Evaluation& e, double contribution, int multiplicity, RNG& rng) {
        result.multiplicity += multiplicity;
        sum += contribution;
        if (contribution > 0 && (result.chosen.prim < 0 || rng.uniform() * sum < contribution)) {
            result.chosen = z;
            chosen = e;
        }
    }
    void finish() {
        if (chosen.target > 0 && result.multiplicity > 0)
            result.weight = sum / (result.multiplicity * chosen.target);
    }
};

// Streams k light candidates through a reservoir.
inline Stream initial(const World& world, const Hit& hit, Vec wo, RNG& rng, int k, TraceStats& stats) {
    Stream stream;
    for (int i = 0; i < k; ++i) {
        const auto z = sampleLightPoint(world, rng);
        if (z.prim < 0) break;
        const auto e = evaluate(world, hit, wo, z);
        ++stats.candidates;
        stream.consider(z, e, e.target / e.areaPdf, 1, rng);
    }
    stream.finish();
    return stream;
}

// Accepts a donor only on the same material, with a similar normal and close by.
inline bool compatible(const Hit& hit, const Donor& donor) {
    const double maxDistance = 0.12 * hit.t;
    return donor.reservoir.multiplicity > 0 && donor.mat == hit.mat && dot(donor.n, hit.n) > 0.82 &&
           length2(donor.p - hit.p) < maxDistance * maxDistance;
}

// Combines the pixel's own reservoir with up to three compatible neighbors.
inline Stream spatial(const World& world, const Hit& hit, Vec wo, RNG& rng, const DonorView& view,
                      TraceStats& stats) {
    Stream stream;
    if (!view.data) return stream;
    // Center plus three distinct offsets within a three-pixel radius. Rotation
    // is independent of every reservoir's candidate draw and selected light.
    constexpr std::array<std::array<int, 2>, 8> ring = {
        {{{3, 0}}, {{2, 2}}, {{0, 3}}, {{-2, 2}}, {{-3, 0}}, {{-2, -2}}, {{0, -3}}, {{2, -2}}}};
    const int first = std::min(7, int(rng.uniform() * 8));
    for (int i = -1; i < 3; ++i) {
        int x = view.x, y = view.y;
        if (i >= 0) {
            const auto& d = ring[(first + 3 * i) & 7];
            x += d[0];
            y += d[1];
        }
        if (x < 0 || y < 0 || x >= view.width || y >= view.height) continue;
        const Donor& donor = view.data[y * view.width + x];
        if (!compatible(hit, donor)) continue;
        const auto& r = donor.reservoir;
        const auto e = evaluate(world, hit, wo, r.chosen);
        ++stats.merges;
        stream.consider(r.chosen, e, e.target * r.weight * r.multiplicity, r.multiplicity, rng);
    }
    stream.finish();
    return stream;
}

// Direct light from the RIS or spatial estimator. Costs a single shadow ray.
inline Vec directReservoir(const World& world, const Hit& hit, Vec wo, RNG& rng, int k, DirectMode mode,
                           const DonorView& view, TraceStats& stats) {
    Stream stream;
    if (mode == DirectMode::Spatial) stream = spatial(world, hit, wo, rng, view, stats);
    if (stream.result.multiplicity == 0) stream = initial(world, hit, wo, rng, k, stats);
    if (maxComp(stream.chosen.rgb) <= 0 || !visible(world, hit, stream.result.chosen, stats)) return {};
    return stream.chosen.rgb * stream.result.weight;
}
}  // namespace di

// Builds the reservoir that a pixel offers to its neighbors.
inline Donor makeDonor(const World& world, Ray cameraRay, RNG& rng, int candidates, TraceStats& stats) {
    Donor donor;
    if (world.lights.empty()) return donor;
    Hit hit{};
    ++stats.pathRays;
    if (!world.intersect(cameraRay, hit)) return donor;
    const auto kind = world.mats[hit.mat].kind;
    if (kind == Kind::Emit || isDelta(kind)) return donor;
    donor.p = hit.p;
    donor.n = hit.n;
    donor.mat = hit.mat;
    donor.reservoir = di::initial(world, hit, -cameraRay.d, rng, candidates, stats).result;
    return donor;
}

// Estimates the radiance along a camera ray. Photons replace caustic paths only where the map is active.
inline Vec tracePath(const World& world, Ray ray, RNG& rng, DirectMode mode, int depth, int candidates,
                     const DonorView& view, const CausticMap* photons, TraceStats& stats) {
    Vec radiance{}, throughput(1), previousPoint{};
    DirectMode previousDirect = DirectMode::PT;
    double previousPdf = 0;
    bool previousDelta = true;
    // A gather replaces only E ... D S+ L, as seen from this receiver D.
    // A subsequent non-delta vertex starts its own, disjoint decision.
    bool gatheredAtReceiver = false;
    int deltaSinceReceiver = 0;
    for (int bounce = 0; bounce <= depth; ++bounce) {
        Hit hit{};
        ++stats.pathRays;
        if (!world.intersect(ray, hit)) {
            radiance += throughput * world.sky;
            break;
        }
        const auto& mat = world.mats[hit.mat];
        const Vec wo = -ray.d;
        if (mat.kind == Kind::Emit) {
            if (!hit.front || (gatheredAtReceiver && deltaSinceReceiver > 0)) break;
            double weight = 1;
            if (!previousDelta && previousDirect == DirectMode::MIS)
                weight = di::powerHeuristic(previousPdf, di::lightSolidAnglePdf(world, previousPoint, hit));
            else if (!previousDelta && previousDirect != DirectMode::PT)
                weight = 0;  // RIS estimated the complete direct integral at the preceding vertex.
            radiance += throughput * mat.color * weight;
            break;
        }
        if (bounce == depth) break;
        const DirectMode direct = (bounce == 0 || mode == DirectMode::PT) ? mode : DirectMode::MIS;
        if (isDelta(mat.kind)) {
            ++deltaSinceReceiver;
        } else {
            deltaSinceReceiver = 0;
            gatheredAtReceiver = false;
            if (photons && mat.kind == Kind::Diffuse && depth - bounce >= 2) {
                ++stats.gathers;
                const auto merge = photons->gather(world, hit, wo, depth - bounce - 1);
                if (merge.active) {
                    gatheredAtReceiver = true;
                    ++stats.photonSwaps;
                    if (bounce == 0) ++stats.primaryPhotonSwaps;
                    radiance += throughput * merge.radiance;
                }
            }
            if (direct == DirectMode::MIS)
                radiance += throughput * di::directMIS(world, hit, wo, rng, stats);
            else if (direct != DirectMode::PT)
                radiance +=
                    throughput * di::directReservoir(world, hit, wo, rng, candidates, direct, view, stats);
        }
        const Scatter sample = sampleBSDF(mat, hit, wo, rng);
        if (sample.pdf <= 0 || maxComp(sample.weight) <= 0) break;
        previousPoint = hit.p;
        previousPdf = sample.pdf;
        previousDelta = sample.delta;
        previousDirect = direct;
        throughput *= sample.weight;
        ray = spawn(hit, sample.wi);
    }
    return radiance;
}
}  // namespace rt
