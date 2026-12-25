// Command-line renderer: pilots, pass scheduling, accumulation and image output.

#include "policy.hpp"
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <set>
#include <sstream>
#include <string>

using namespace rt;
using namespace lab;
namespace fs = std::filesystem;
using Clock = std::chrono::steady_clock;

// Settings from the command line.
struct Options {
    std::string scene, mode = "adaptive", out = "render";
    int width = 480, height = 300, spp = 64, depth = 7,
        threads = std::min(16u, std::max(1u, std::thread::hardware_concurrency()));
    int tile = 16, candidates = 8, pilot = 6, photons = 32000, photonEvery = 12, allocation = 1;
    bool preview = false;
    uint64_t seed = 42;
    double radius = 0, seconds = 0, exposure = 0;
};
static void help() {
    std::cout
        << "Transport Lab | static CPU research renderer\n"
           "transport --scene FILE --out PREFIX [--mode adaptive|mis|ris|spatial|hybrid|pt]\n"
           "  --width 480 --height 300 --spp 64 --depth 7 --threads N --seed 42\n"
           "  --seconds 0 (stop at the first finished pass reaching budget, also capped by spp)\n"
           "  --tile 16 --pilot 6 --candidates 8 --photons 32000 --photon-every 12\n"
           "  --preview 1 (write progressive PPM snapshots; disabled by default)\n"
           "  --allocation 1 (adaptive pixel allocation, 0 to disable) --radius 0 (auto) --exposure 0 (stops for preview only)\n";
}

// Reads and checks the command line.
static Options parse(int argc, char** argv) {
    Options o;
    auto number = [](const std::string& str, double low, double high, bool integer) {
        size_t used = 0;
        double v = std::stod(str, &used);
        if (used != str.size() || !std::isfinite(v) || v < low || v > high || (integer && v != std::floor(v)))
            throw std::invalid_argument("out-of-range value " + str);
        return v;
    };
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--help" || a == "-h") {
            help();
            std::exit(0);
        }
        if (++i >= argc) throw std::invalid_argument("missing value for " + a);
        const std::string s = argv[i];
        if (a == "--scene")
            o.scene = s;
        else if (a == "--out")
            o.out = s;
        else if (a == "--mode")
            o.mode = s;
        else if (a == "--width")
            o.width = int(number(s, 1, 8192, true));
        else if (a == "--height")
            o.height = int(number(s, 1, 8192, true));
        else if (a == "--spp")
            o.spp = int(number(s, 1, 2000000, true));
        else if (a == "--threads")
            o.threads = int(number(s, 1, 256, true));
        else if (a == "--seed")
            o.seed = uint64_t(number(s, 0, 4294967295.0, true));
        else if (a == "--depth")
            o.depth = int(number(s, 1, 64, true));
        else if (a == "--tile")
            o.tile = int(number(s, 4, 128, true));
        else if (a == "--pilot")
            o.pilot = int(number(s, 2, 128, true));
        else if (a == "--candidates")
            o.candidates = int(number(s, 1, 256, true));
        else if (a == "--photons")
            o.photons = int(number(s, 0, 10000000, true));
        else if (a == "--photon-every")
            o.photonEvery = int(number(s, 1, 16384, true));
        else if (a == "--preview")
            o.preview = number(s, 0, 1, true) != 0;
        else if (a == "--allocation")
            o.allocation = int(number(s, 0, 1, true));
        else if (a == "--radius")
            o.radius = number(s, 0, 1e8, false);
        else if (a == "--seconds")
            o.seconds = number(s, 0, 1e9, false);
        else if (a == "--exposure")
            o.exposure = number(s, -20, 20, false);
        else
            throw std::invalid_argument("unknown option " + a);
    }
    const std::set<std::string> modes{"pt", "mis", "ris", "spatial", "hybrid", "adaptive"};
    if (o.scene.empty() || o.out.empty() || !modes.count(o.mode))
        throw std::invalid_argument("a scene, output prefix, and valid mode are required");
    if (uint64_t(o.width) * o.height > 12000000)
        throw std::invalid_argument("maximum canvas is 12 megapixels");
    return o;
}

// Chooses a photon gather radius from the distances the camera sees.
static double suggestRadius(const World& world, const Options& o) {
    std::vector<double> depths;
    for (int i = 0; i < 100; ++i) {
        Hit h;
        if (world.intersect(world.cameraRay(((i % 10) + .5) * o.width / 10, ((i / 10) + .5) * o.height / 10,
                                            o.width, o.height),
                            h))
            depths.push_back(h.t);
    }
    if (depths.empty()) return std::max(.0001, world.scale * .005);
    std::sort(depths.begin(), depths.end());
    Vec a = world.cameraRay(.5 * o.width, 0, o.width, o.height).d;
    Vec b = world.cameraRay(.5 * o.width, o.height, o.width, o.height).d;
    return std::max(1e-6, .016 * length(a - b) * depths[depths.size() / 2]);
}

// Name and map color of each estimator.
static const char* name(DirectMode mode) {
    if (mode == DirectMode::RIS) return "ris";
    if (mode == DirectMode::Spatial) return "spatial";
    if (mode == DirectMode::PT) return "pt";
    return "mis";
}
static Vec routeColor(DirectMode mode) {
    if (mode == DirectMode::RIS) return {233, 174, 67};
    if (mode == DirectMode::Spatial) return {42, 182, 167};
    if (mode == DirectMode::PT) return {120, 124, 132};
    return {71, 128, 174};
}

// Linear value to an 8-bit display value.
static int displayChannel(double x) {
    // Narkowicz ACES filmic fit followed by the standard sRGB transfer.
    const double v = std::clamp(x * (2.51 * x + .03) / (x * (2.43 * x + .59) + .14), 0.0, 1.0);
    return int(255 * (v <= .0031308 ? 12.92 * v : 1.055 * std::pow(v, 1 / 2.4) - .055) + .5);
}

// Opens a file that throws on write errors instead of losing data quietly.
static std::ofstream output(const std::string& path) {
    std::ofstream f(path, std::ios::binary);
    f.exceptions(std::ios::failbit | std::ios::badbit);
    return f;
}

// Writes the current average as a PPM image for the viewer.
static void writePreview(const Options& o, const std::vector<Vec>& film, const std::vector<int>& counts,
                         int pass) {
    auto snapshot = output(o.out + "_preview_" + std::to_string(pass) + ".ppm");
    snapshot << "P6\n" << o.width << " " << o.height << "\n255\n";
    std::vector<unsigned char> row(size_t(o.width) * 3);
    const double exposure = std::exp2(o.exposure);
    for (int y = 0; y < o.height; ++y) {
        for (int x = 0; x < o.width; ++x) {
            int i = y * o.width + x;
            const Vec v = film[i] / double(counts[i]);
            for (int c = 0; c < 3; ++c)
                row[3 * x + c] = static_cast<unsigned char>(displayChannel(std::max(0., v[c]) * exposure));
        }
        snapshot.write(reinterpret_cast<const char*>(row.data()), std::streamsize(row.size()));
    }
    snapshot.close();
    std::cout << "PREVIEW " << pass << std::endl;
}

// Runs the pilots, then passes until the sample or time budget is used up.
static void render(const Options& o) {
    const auto start = Clock::now();
    auto elapsed = [&] { return std::chrono::duration<double>(Clock::now() - start).count(); };
    World world(o.scene);
    DirectMode initial = DirectMode::MIS;
    if (o.mode == "pt") initial = DirectMode::PT;
    if (o.mode == "ris") initial = DirectMode::RIS;
    if (o.mode == "spatial") initial = DirectMode::Spatial;
    Routing router(o.width, o.height, o.tile, initial);
    TraceStats pilotWork, work;
    if (o.mode == "adaptive" && !world.lights.empty())
        pilotWork = router.fit(world, o.seed, o.pilot, o.candidates, o.threads, o.depth);
    std::vector<double> rates;
    if (o.mode == "adaptive" && o.allocation && !world.lights.empty())
        rates = router.allocation(world, o.threads);
    const double setupSeconds = elapsed();
    const int pixels = o.width * o.height;
    const bool spatial =
        std::find(router.arm.begin(), router.arm.end(), DirectMode::Spatial) != router.arm.end();
    std::vector<Donor> donors(spatial ? pixels : 0);
    std::vector<unsigned char> donorMask(spatial ? pixels : 0);
    if (spatial)
        for (int y = 0; y < o.height; ++y)
            for (int x = 0; x < o.width; ++x) donorMask[y * o.width + x] = router.needsDonor(x, y);
    bool hasSpec = std::any_of(world.prims.begin(), world.prims.end(),
                               [&](const Prim& p) { return isDelta(world.mats[p.mat].kind); });
    const bool useMap = (o.mode == "adaptive" || o.mode == "hybrid") && o.photons > 0 && hasSpec &&
                        !world.lights.empty() && o.depth >= 2;
    const double initialRadius = useMap ? (o.radius > 0 ? o.radius : suggestRadius(world, o)) : 0;
    CausticMap caustics;
    uint64_t emitted = 0, photonRays = 0, pilotDeposits = 0, productionDeposits = 0;
    std::vector<Vec> film(pixels);
    std::vector<int> active(pixels), counts(pixels);
    std::vector<double> phase(pixels);
    if (!rates.empty())
        for (int i = 0; i < pixels; ++i) {
            RNG rng(stream(o.seed, 31, 0, i));
            phase[i] = rng.uniform();
        }
    std::vector<TraceStats> rows(o.height);
    int completed = 0, batches = 0;
    double photonSeconds = 0, finalRadius = 0, lastPreview = 0;
    if (o.preview && fs::path(o.out).has_parent_path()) fs::create_directories(fs::path(o.out).parent_path());
    for (int pass = 0; pass < o.spp; ++pass) {
        if (useMap && pass % o.photonEvery == 0) {
            const auto before = Clock::now();
            finalRadius = initialRadius * std::pow(1.0 + batches, -1.0 / 6);
            caustics.build(world, stream(o.seed, 97, batches, 0), o.photons, float(finalRadius), o.depth - 1);
            ++batches;
            emitted += caustics.emitted;
            photonRays += caustics.rays;
            pilotDeposits += caustics.pilotDeposits;
            productionDeposits += caustics.productionDeposits;
            photonSeconds += std::chrono::duration<double>(Clock::now() - before).count();
        }
        if (spatial)
            parallelRows(o.height, o.threads, [&](int y) {
                for (int x = 0; x < o.width; ++x) {
                    int i = y * o.width + x;
                    if (!donorMask[i]) continue;
                    RNG sample(stream(o.seed, 21, pass, i));
                    const double jx = sample.uniform(), jy = sample.uniform();
                    donors[i] = makeDonor(world, world.cameraRay(x + jx, y + jy, o.width, o.height), sample,
                                          o.candidates, rows[y]);
                }
            });
        parallelRows(o.height, o.threads, [&](int y) {
            for (int x = 0; x < o.width; ++x) {
                const int i = y * o.width + x;
                const int target = rates.empty() ? pass + 1 : 1 + int(pass * rates[i] + phase[i]);
                for (; counts[i] < target; ++counts[i]) {
                    const int seq = counts[i];
                    RNG sample(stream(o.seed, 23, seq, i));
                    const auto [jx, jy] = cameraJitter(seq, stream(o.seed, 22, 0, i));
                    const Ray camera = world.cameraRay(x + jx, y + jy, o.width, o.height);
                    const DonorView view{spatial ? donors.data() : nullptr, o.width, o.height, x, y};
                    const auto before = rows[y].primaryPhotonSwaps;
                    film[i] += tracePath(world, camera, sample, router.arm[router.id(x, y)], o.depth,
                                         o.candidates, view, useMap ? &caustics : nullptr, rows[y]);
                    active[i] += int(rows[y].primaryPhotonSwaps - before);
                }
            }
        });
        ++completed;
        const double seconds = elapsed();
        if (completed <= 5 || completed % 4 == 0 || completed == o.spp || (o.seconds && seconds >= o.seconds))
            std::cout << "PASS " << completed << ' ' << o.spp << ' ' << std::fixed << std::setprecision(4)
                      << seconds << std::endl;
        if (o.preview && (completed == 1 || seconds - lastPreview >= 2.0)) {
            writePreview(o, film, counts, completed);
            lastPreview = elapsed();
        }
        if (o.seconds > 0 && seconds >= o.seconds) break;
    }
    const double elapsedSeconds = elapsed();
    for (const auto& row : rows) addStats(work, row);
    const auto parent = fs::path(o.out).parent_path();
    if (!parent.empty()) fs::create_directories(parent);
    auto preview = output(o.out + ".ppm"), linear = output(o.out + ".pfm"),
         route = output(o.out + "_route.ppm");
    preview << "P6\n" << o.width << " " << o.height << "\n255\n";
    route << "P6\n" << o.width << " " << o.height << "\n255\n";
    uint16_t endian = 1;
    linear << "PF\n"
           << o.width << " " << o.height << "\n"
           << (*reinterpret_cast<unsigned char*>(&endian) ? "-1.0" : "1.0") << "\n";
    for (int y = 0; y < o.height; ++y)
        for (int x = 0; x < o.width; ++x) {
            int i = y * o.width + x;
            int flipped = (o.height - 1 - y) * o.width + x;
            Vec value = film[i] / double(counts[i]), bottom = film[flipped] / double(counts[flipped]);
            double fraction = double(active[i]) / counts[i];
            Vec ink =
                routeColor(router.arm[router.id(x, y)]) * (1 - fraction) + Vec{232, 123, 170} * fraction;
            for (int c = 0; c < 3; ++c) {
                if (!std::isfinite(value[c]) || value[c] < -1e-9)
                    throw std::runtime_error("invalid film sample");
                preview.put(char(displayChannel(std::max(0., value[c]) * std::exp2(o.exposure))));
                route.put(char(std::clamp(ink[c] + .5, 0., 255.)));
                float f = float(bottom[c]);
                linear.write(reinterpret_cast<const char*>(&f), sizeof(f));
            }
        }
    uint64_t totalSamples = 0;
    for (int count : counts) totalSamples += count;
    auto stats = output(o.out + ".json");
    stats << std::setprecision(10) << "{\n \"mode\": \"" << o.mode << "\", \"seed\": " << o.seed
          << ", \"width\": " << o.width << ", \"height\": " << o.height << ", \"spp\": " << completed
          << ", \"mean_spp\": " << double(totalSamples) / pixels
          << ", \"min_spp\": " << *std::min_element(counts.begin(), counts.end())
          << ", \"max_spp\": " << *std::max_element(counts.begin(), counts.end())
          << ", \"coverage_probe_rays\": " << (rates.empty() ? 0 : uint64_t(pixels) * 4)
          << ", \"depth\": " << o.depth << ", \"threads\": " << o.threads
          << ", \"seconds\": " << elapsedSeconds << ", \"setup_and_pilot_seconds\": " << setupSeconds
          << ", \"photon_build_seconds\": " << photonSeconds << ", \"primitives\": " << world.prims.size()
          << ", \"light_primitives\": " << world.lights.size()
          << ", \"pilot_rays\": " << pilotWork.pathRays + pilotWork.shadowRays
          << ", \"pilot_candidates\": " << pilotWork.candidates << ", \"path_rays\": " << work.pathRays
          << ", \"shadow_rays\": " << work.shadowRays << ", \"candidates\": " << work.candidates
          << ", \"merges\": " << work.merges << ", \"photon_batches\": " << batches
          << ", \"photon_emissions\": " << emitted << ", \"photon_rays\": " << photonRays
          << ", \"pilot_deposits\": " << pilotDeposits << ", \"production_deposits\": " << productionDeposits
          << ", \"initial_radius\": " << initialRadius << ", \"final_radius\": " << finalRadius
          << ", \"gather_calls\": " << work.gathers << ", \"photon_activations\": " << work.photonSwaps
          << ", \"primary_photon_activations\": " << work.primaryPhotonSwaps << ", \"tile\": " << o.tile
          << ", \"tile_cols\": " << router.cols << ", \"tile_rows\": " << router.rows << ", \"routes\": [";
    for (size_t t = 0; t < router.arm.size(); ++t)
        stats << (t ? "," : "") << '"' << name(router.arm[t]) << '"';
    stats << "], \"pilot_scores\": [";
    for (size_t t = 0; t < router.scores.size(); ++t) {
        const auto& s = router.scores[t];
        stats << (t ? "," : "") << '[' << s[0] << ',' << s[1] << ',' << s[2] << ']';
    }
    stats << "]\n}\n";
}
int main(int argc, char** argv) {
    try {
        render(parse(argc, argv));
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "Transport Lab: " << e.what() << '\n';
        return 1;
    }
}
