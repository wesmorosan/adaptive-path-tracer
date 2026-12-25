// Independent high-sample cropped MIS reference, using the full film's camera,
// resolution, digital shift, sample indices and path-seed assignment.
#include "../src/policy.hpp"
#include <array>
#include <chrono>
#include <fstream>
#include <iostream>
#include <string>

int main(int argc, char** argv) {
    try {
        if (argc != 13)
            throw std::invalid_argument(
                "scene width height depth threads seed spp left top right bottom output.pfm");
        using namespace rt;
        using namespace lab;
        World world(argv[1]);
        const int w = std::stoi(argv[2]), h = std::stoi(argv[3]), depth = std::stoi(argv[4]);
        const int threads = std::stoi(argv[5]), spp = std::stoi(argv[7]);
        const uint64_t seed = std::stoull(argv[6]);
        const int left = std::stoi(argv[8]), top = std::stoi(argv[9]), right = std::stoi(argv[10]),
                  bottom = std::stoi(argv[11]);
        if (left < 0 || top < 0 || right > w || bottom > h || right <= left || bottom <= top || spp <= 0 ||
            threads <= 0)
            throw std::invalid_argument("invalid crop or render settings");
        const int cw = right - left, ch = bottom - top;
        std::vector<Vec> film(size_t(cw) * ch);
        parallelRows(ch, threads, [&](int row) {
            for (int col = 0; col < cw; ++col) {
                int x = left + col, y = top + row;
                size_t i = size_t(y) * w + x;
                uint64_t shift = stream(seed, 22, 0, i);
                Vec total;
                TraceStats stats;
                for (int pass = 0; pass < spp; ++pass) {
                    const auto [jx, jy] = cameraJitter(pass, shift);
                    RNG sample(stream(seed, 23, pass, i));
                    const Ray camera = world.cameraRay(x + jx, y + jy, w, h);
                    total += tracePath(world, camera, sample, DirectMode::MIS, depth, 1, {}, nullptr, stats);
                }
                film[(ch - 1 - row) * cw + col] = total / double(spp);
            }
        });
        std::ofstream out(argv[12], std::ios::binary);
        out.exceptions(std::ios::failbit | std::ios::badbit);
        uint16_t endian = 1;
        out << "PF\n"
            << cw << ' ' << ch << "\n"
            << (*reinterpret_cast<unsigned char*>(&endian) ? "-1.0" : "1.0") << '\n';
        for (Vec value : film)
            for (int c = 0; c < 3; ++c) {
                float f = float(value[c]);
                out.write(reinterpret_cast<const char*>(&f), sizeof(f));
            }
        return 0;
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
