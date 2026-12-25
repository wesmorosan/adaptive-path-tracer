// Checks intersections, sampling and scene loading against known answers.

#include "../src/world.hpp"
#include <iostream>

using namespace rt;
void check(bool v, const char* msg) {
    if (!v) throw std::runtime_error(msg);
}
bool close(double a, double b, double e = 1e-8) { return std::abs(a - b) < e; }
int main(int argc, char** argv) {
    try {
        const World world(argc > 1 ? argv[1] : "tests/fixtures/geometry.scene");
        Hit h;
        check(world.intersect(world.cameraRay(50, 50, 100, 100), h), "center ray missed");
        check(h.front && close(h.t, 4) && close(h.n.z, 1), "incorrect sphere entry");
        const auto glass = world.mats[h.mat];
        RNG rng(2026);
        int refl = 0;
        for (int i = 0; i < 50000; ++i) {
            auto s = sampleBSDF(glass, h, Vec(0, 0, 1), rng);
            check(s.delta, "dielectric scatter must be delta");
            if (s.wi.z > 0) {
                ++refl;
                check(close(s.pdf, .04), "Fresnel R");
            } else {
                check(close(s.pdf, .96) && close(s.weight.x, .9 / (1.5 * 1.5)), "camera transmission factor");
                auto r = spawn(h, s.wi);
                Hit exit;
                check(world.intersect(r, exit) && !exit.front && close(exit.t, 2, 1e-6), "sphere exit");
                break;
            }
        }
        refl = 0;
        for (int i = 0; i < 50000; ++i) {
            auto s = sampleBSDF(glass, h, Vec(0, 0, 1), rng, false);
            if (s.wi.z > 0)
                ++refl;
            else
                check(close(s.weight.x, .9), "flux transmission factor");
        }
        check(close(refl / 50000., .04, .0035), "sampled Fresnel frequency");
        Hit bent = h;
        bent.n = normalize(Vec(.4, 0, 1));
        Material mirror;
        mirror.kind = Kind::Mirror;
        auto spec = sampleBSDF(mirror, bent, Vec(0, 0, 1), rng, false);
        check(close(spec.wi.z, 1) && close(spec.wi.x, 0), "smooth-mesh mirror interface");
        Hit inner = h;
        inner.front = false;
        inner.n = -inner.ng;
        auto tir = sampleBSDF(glass, inner, normalize(Vec(.9, 0, -.43)), rng);
        check(close(tir.pdf, 1) && tir.wi.z < 0, "total internal reflection");
        check(!world.occluded({{0, 0, 5}, {0, 0, -1}}, 3.99), "false shadow hit");
        check(world.occluded({{0, 0, 5}, {0, 0, -1}}, 4.01), "missing sphere shadow");
        check(world.intersect({{2.5, -.5, 2}, {0, 0, -1}}, h), "missing OBJ triangle");
        auto surf = albedo(world.mats[h.mat], h);
        check(close(h.u, .25) && close(h.v, .25) && close(surf.x, .5) && close(surf.y, 0) && close(surf.z, 0),
              "OBJ UV, material or texture orientation");
        check(world.intersect({{-2.5, 0, 5}, {0, 0, -1}}, h) && h.front && close(h.t, 4), "box +Z face");
        double sum = 0;
        for (int id : world.lights) sum += world.lightPmf(id);
        check(close(sum, 1) && world.lights.size() == 4, "emitter PMF");
        int strong = 0;
        for (int i = 0; i < 50000; ++i) {
            int id = world.sampleLight(rng);
            if (world.mats[world.prims[id].mat].color.x == 3) ++strong;
            auto p = world.sampleSurface(id, rng);
            check(close(p.n.y, -1) && close(p.p.y, 4), "quad area sample winding");
        }
        check(close(strong / 50000., .75, .009), "emitter PMF frequency");
        Hit flat;
        flat.n = flat.ng = {0, 0, 1};
        const auto metal = world.mats[2];
        Vec wo = normalize(Vec(.85, 0, .4));
        int accepted = 0;
        double integrated = 0;
        for (int i = 0; i < 100000; ++i) {
            auto s = sampleBSDF(metal, flat, wo, rng);
            if (s.pdf > 0) {
                ++accepted;
                Vec f = eval(metal, flat, wo, s.wi);
                check(close(f.x * dot(s.wi, flat.n) / s.pdf, s.weight.x), "GGX throughput");
            }
            double z = rng.uniform(), phi = 2 * Pi * rng.uniform(), r = std::sqrt(1 - z * z);
            integrated += pdf(metal, flat, wo, {r * std::cos(phi), r * std::sin(phi), z}) * 2 * Pi;
        }
        check(close(integrated / 100000., accepted / 100000., .025), "GGX PDF vs sampled valid mass");
        std::cout << "PASS geometry, UV texture, light PMF, Fresnel transmission and GGX sampling\n";
    } catch (const std::exception& e) {
        std::cerr << e.what() << "\n";
        return 1;
    }
}
