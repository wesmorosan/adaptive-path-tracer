#pragma once
// Vectors, materials, geometry and the scene. The renderer depends on nothing but the standard library.

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <limits>
#include <map>
#include <memory>
#include <numeric>
#include "texture.hpp"
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace rt {

constexpr double Pi = 3.14159265358979323846;

// Three doubles, used for points, directions and colors.
struct Vec {
    double x = 0, y = 0, z = 0;
    Vec() = default;
    explicit Vec(double v) : x(v), y(v), z(v) {}
    Vec(double a, double b, double c) : x(a), y(b), z(c) {}
    double operator[](int a) const { return a == 0 ? x : (a == 1 ? y : z); }
    Vec& operator+=(Vec b) {
        x += b.x;
        y += b.y;
        z += b.z;
        return *this;
    }
    Vec& operator*=(Vec b) {
        x *= b.x;
        y *= b.y;
        z *= b.z;
        return *this;
    }
    Vec& operator*=(double b) {
        x *= b;
        y *= b;
        z *= b;
        return *this;
    }
    Vec& operator/=(double b) { return (*this) *= (1 / b); }
};
inline Vec operator+(Vec a, Vec b) { return a += b; }
inline Vec operator-(Vec a, Vec b) { return Vec(a.x - b.x, a.y - b.y, a.z - b.z); }
inline Vec operator-(Vec a) { return Vec(-a.x, -a.y, -a.z); }
inline Vec operator*(Vec a, Vec b) { return a *= b; }
inline Vec operator*(Vec a, double b) { return a *= b; }
inline Vec operator*(double b, Vec a) { return a *= b; }
inline Vec operator/(Vec a, double b) { return a /= b; }
inline double dot(Vec a, Vec b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline Vec cross(Vec a, Vec b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
inline double length2(Vec v) { return dot(v, v); }
inline double length(Vec v) { return std::sqrt(length2(v)); }
inline Vec normalize(Vec v) {
    double l = length(v);
    return l > 0 ? v / l : Vec{};
}
inline double lum(Vec v) { return .2126 * v.x + .7152 * v.y + .0722 * v.z; }
inline double maxComp(Vec v) { return std::max({v.x, v.y, v.z}); }
inline Vec reflect(Vec d, Vec n) { return d - 2 * dot(d, n) * n; }
inline Vec faceNormal(const struct Hit&);

// SplitMix64 generator. Every pixel and pass owns one, so results do not depend on the thread count.
struct RNG {
    uint64_t state;
    explicit RNG(uint64_t seed) : state(seed) {}
    double uniform() {
        // SplitMix64 followed by an exact conversion of the top 53 bits.
        auto z = (state += 0x9e3779b97f4a7c15ULL);
        z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ULL;
        z = (z ^ (z >> 27)) * 0x94d049bb133111ebULL;
        return double((z ^ (z >> 31)) >> 11) * 0x1.0p-53;
    }
};

// Origin and direction.
struct Ray {
    Vec o, d;
};

// Nearest intersection, with the shading normal n and the geometric normal ng.
struct Hit {
    double t = 0;
    Vec p, n, ng;
    bool front = true;
    int prim = -1, mat = -1;
    double u = 0, v = 0;
};
inline Vec faceNormal(const Hit& h) { return h.front ? h.ng : -h.ng; }

// Starts a ray slightly off the surface, on the side it is heading to.
inline Ray spawn(const Hit& h, Vec d) {
    const double e = 1e-8 + 1e-12 * std::max({std::abs(h.p.x), std::abs(h.p.y), std::abs(h.p.z)});
    return {h.p + (dot(d, h.ng) >= 0 ? e : -e) * h.ng, d};
}
enum class Kind { Diffuse, Metal, Mirror, Glass, Emit };

// Surface description. "alternate" and "frequency" define an optional checker pattern.
struct Material {
    Kind kind = Kind::Diffuse;
    Vec color{.7};
    double roughness = .35, ior = 1.5;
    Vec alternate;
    double frequency = 0;
    std::shared_ptr<const TextureImage> texture;
};

// Ideal mirrors and glass scatter into single directions and cannot be sampled by light sampling.
inline bool isDelta(Kind k) { return k == Kind::Mirror || k == Kind::Glass; }

// Base color with checker pattern and texture.
inline Vec albedo(const Material& m, Vec p) {
    if (m.frequency > 0) {
        double cells = std::floor(p.x * m.frequency) + std::floor(p.z * m.frequency);
        if (std::fmod(std::abs(cells), 2.0) >= 1.0) return m.alternate;
    }
    return m.color;
}
inline Vec albedo(const Material& m, const Hit& h) {
    Vec base = albedo(m, h.p);
    if (!m.texture) return base;
    auto t = m.texture->sample(h.u, h.v);
    return base * Vec(t[0], t[1], t[2]);
}

// Orthonormal basis around a normal.
struct Frame {
    Vec x, y, z;
    explicit Frame(Vec n) : z(n) {
        Vec up = std::abs(n.z) < .99 ? Vec(0, 0, 1) : Vec(0, 1, 0);
        x = normalize(cross(up, z));
        y = cross(z, x);
    }
    Vec local(Vec w) const { return {dot(w, x), dot(w, y), dot(w, z)}; }
    Vec world(Vec w) const { return w.x * x + w.y * y + w.z * z; }
};

// Cosine-weighted direction around n.
inline Vec cosineHemisphere(Vec n, RNG& rng) {
    double u = rng.uniform(), p = 2 * Pi * rng.uniform(), r = std::sqrt(u);
    return Frame(n).world({r * std::cos(p), r * std::sin(p), std::sqrt(1 - u)});
}

// GGX microfacet model: distribution, Smith masking, roughness mapping and Schlick's Fresnel term.
inline double ggxD(double nh, double a) {
    double s = (a * a - 1) * nh * nh + 1;
    return a * a / (Pi * s * s);
}
inline double ggxSmithG1(double nv, double a) {
    if (nv <= 0) return 0;
    return 2 * nv / (nv + std::sqrt(a * a + (1 - a * a) * nv * nv));
}
inline double ggxAlpha(const Material& m) { return std::max(.002, m.roughness * m.roughness); }
inline Vec fresnelSchlick(Vec f0, double vh) {
    return f0 + (Vec(1) - f0) * std::pow(std::clamp(1 - vh, 0.0, 1.0), 5);
}
inline bool validReflection(const Hit& h, Vec wo, Vec wi) {
    return dot(faceNormal(h), wi) > 0 && dot(h.n, wi) > 0 && dot(h.n, wo) > 0;
}

// BSDF value and sampling density for the non-ideal materials.
inline Vec eval(const Material& m, const Hit& h, Vec wo, Vec wi) {
    if (!validReflection(h, wo, wi)) return {};
    if (m.kind == Kind::Diffuse) return albedo(m, h) / Pi;
    if (m.kind != Kind::Metal) return {};
    Vec wh = normalize(wo + wi);
    double nv = dot(h.n, wo), nl = dot(h.n, wi), a = ggxAlpha(m);
    double smith = ggxSmithG1(nv, a) * ggxSmithG1(nl, a);
    return fresnelSchlick(albedo(m, h), dot(wo, wh)) * (ggxD(dot(h.n, wh), a) * smith / (4 * nv * nl));
}
inline double pdf(const Material& m, const Hit& h, Vec wo, Vec wi) {
    if (!validReflection(h, wo, wi)) return 0;
    if (m.kind == Kind::Diffuse) return dot(h.n, wi) / Pi;
    if (m.kind != Kind::Metal) return 0;
    double a = ggxAlpha(m), nv = dot(h.n, wo);
    Vec wh = normalize(wi + wo);
    return ggxD(dot(h.n, wh), a) * ggxSmithG1(nv, a) / (4 * nv);
}
inline Vec sampleVisibleGGX(Vec wo, double a, RNG& rng) {
    // Isotropic GGX visible-normal sampling in a frame with local +Z normal.
    // Heitz, JCGT 7(4), 2018, https://jcgt.org/published/0007/04/01/
    Vec v = normalize({a * wo.x, a * wo.y, wo.z});
    Vec tx = v.x * v.x + v.y * v.y > 1e-20 ? normalize(Vec(-v.y, v.x, 0)) : Vec(1, 0, 0);
    Vec ty = cross(v, tx);
    double r = std::sqrt(rng.uniform()), phi = 2 * Pi * rng.uniform();
    double x = r * std::cos(phi), y = r * std::sin(phi), s = .5 * (1 + v.z);
    y = (1 - s) * std::sqrt(std::max(0., 1 - x * x)) + s * y;
    Vec wh = x * tx + y * ty + std::sqrt(std::max(0., 1 - x * x - y * y)) * v;
    return normalize({a * wh.x, a * wh.y, std::max(0., wh.z)});
}

// A sampled direction, with weight = BSDF * cosine / density.
struct Scatter {
    Vec wi, weight;
    double pdf = 0;
    bool delta = false;
};
inline Scatter sampleBSDF(const Material& m, const Hit& h, Vec wo, RNG& rng, bool radiance = true) {
    if (m.kind == Kind::Glass) {
        // Smooth dielectric interfaces use the geometric normal. Materials describe
        // closed air/object boundaries. eta rel = incoming IOR / outgoing IOR.
        Vec n = faceNormal(h);
        double eta = h.front ? 1 / m.ior : m.ior;
        double co = std::clamp(dot(n, wo), 0., 1.);
        double st2 = eta * eta * std::max(0., 1 - co * co);
        if (st2 >= 1) return {reflect(-wo, n), Vec(1), 1, true};
        double ct = std::sqrt(1 - st2);
        double fs = (eta * co - ct) / (eta * co + ct), fp = (co - eta * ct) / (co + eta * ct);
        double f = .5 * (fs * fs + fp * fp);
        if (rng.uniform() < f) return {reflect(-wo, n), Vec(1), f, true};
        Vec wi = normalize(eta * (-wo) + (eta * co - ct) * n);
        return {wi, m.color * (radiance ? eta * eta : 1.), 1 - f, true};
    }
    if (m.kind == Kind::Mirror) {
        // Exact interfaces use the geometric normal in both camera and photon
        // transport. Interpolated normals only modulate non-delta scattering.
        return {reflect(-wo, faceNormal(h)), m.color, 1, true};
    }
    if (m.kind == Kind::Emit || dot(wo, h.n) <= 0) return {};
    Vec wi;
    if (m.kind == Kind::Diffuse) {
        wi = cosineHemisphere(h.n, rng);
        if (!validReflection(h, wo, wi)) return {};
        return {wi, albedo(m, h), dot(h.n, wi) / Pi, false};
    }
    Frame basis(h.n);
    Vec wh = basis.world(sampleVisibleGGX(basis.local(wo), ggxAlpha(m), rng));
    wi = reflect(-wo, wh);
    double p = pdf(m, h, wo, wi);
    if (p <= 0) return {};
    return {wi, eval(m, h, wo, wi) * (dot(h.n, wi) / p), p, false};
}

// Axis-aligned bounding box.
struct Bounds {
    Vec lo{std::numeric_limits<double>::infinity()}, hi{-std::numeric_limits<double>::infinity()};
    void include(Vec p) {
        lo = {std::min(lo.x, p.x), std::min(lo.y, p.y), std::min(lo.z, p.z)};
        hi = {std::max(hi.x, p.x), std::max(hi.y, p.y), std::max(hi.z, p.z)};
    }
    void include(const Bounds& b) {
        include(b.lo);
        include(b.hi);
    }
    Vec mid() const { return (lo + hi) * .5; }
    double area() const {
        Vec d = hi - lo;
        return 2 * (d.x * d.y + d.y * d.z + d.z * d.x);
    }
};

// A sphere or a triangle.
struct Prim {
    int mat = -1;
    double area = 0;
    Bounds bounds;
    int lightSlot = -1;
    // Sphere: a=center and r>0. Triangle: a=origin, b,c=edge vectors.
    Vec a, b, c, ng;
    double r = 0;
    int normalIndex = -1, uvIndex = -1;
};

// A point on a light source.
struct SurfaceSample {
    Vec p, n;
};

// A loaded scene with its bounding volume hierarchy and light table.
class World {
    struct Node {
        Bounds bounds;
        int start = 0, count = 0, left = -1, right = -1;
    };
    std::vector<Node> nodes;
    std::vector<int> order;
    std::vector<std::array<Vec, 3>> smooth;
    std::vector<std::array<Vec, 3>> triangleUVs;
    std::vector<double> lightCDF, lightPMFs;
    Vec eye{0, 1, 5}, target{0, 1, 0}, up{0, 1, 0}, forward, right, viewUp;
    double vfov = 40, tangent = 0;
    std::map<std::string, int> names;
    static constexpr int bins = 12;
    int buildNode(int start, int end, int level = 0) {
        Node node;
        Bounds centers;
        for (int i = start; i < end; ++i) {
            const auto& box = prims[order[i]].bounds;
            node.bounds.include(box);
            centers.include(box.mid());
        }
        int me = int(nodes.size());
        nodes.push_back(node);
        int n = end - start;
        if (n <= 4) {
            nodes[me].start = start;
            nodes[me].count = n;
            return me;
        }
        Vec span = centers.hi - centers.lo;
        int axis = 0, cut = -1;
        double best = std::numeric_limits<double>::infinity();
        auto bin = [&](int id, int a) {
            double x = (prims[id].bounds.mid()[a] - centers.lo[a]) / span[a];
            return std::clamp(int(x * bins), 0, bins - 1);
        };
        for (int a = 0; a < 3; ++a) {
            if (span[a] < 1e-15 || level >= 48) continue;
            std::array<Bounds, bins> boxes{}, suffix{};
            std::array<int, bins> counts{}, nSuffix{};
            for (int i = start; i < end; ++i) {
                int b = bin(order[i], a);
                ++counts[b];
                boxes[b].include(prims[order[i]].bounds);
            }
            Bounds box;
            int k = 0;
            for (int b = bins - 1; b >= 0; --b) {
                if (counts[b]) box.include(boxes[b]);
                k += counts[b];
                suffix[b] = box;
                nSuffix[b] = k;
            }
            Bounds prefix;
            k = 0;
            for (int b = 0; b + 1 < bins; ++b) {
                if (counts[b]) prefix.include(boxes[b]);
                k += counts[b];
                if (!k || !nSuffix[b + 1]) continue;
                double cost = k * prefix.area() + nSuffix[b + 1] * suffix[b + 1].area();
                if (cost < best) {
                    best = cost;
                    axis = a;
                    cut = b;
                }
            }
        }
        int mid = start + n / 2;
        if (cut >= 0) {
            auto it = std::partition(order.begin() + start, order.begin() + end,
                                     [&](int id) { return bin(id, axis) <= cut; });
            mid = int(it - order.begin());
        }
        nodes[me].left = buildNode(start, mid, level + 1);
        nodes[me].right = buildNode(mid, end, level + 1);
        return me;
    }
    static bool boxHit(const Bounds& b, const Ray& r, Vec inv, double tMax, double& tNear) {
        double lo = 0, hi = tMax;
        for (int a = 0; a < 3; ++a) {
            if (!std::isfinite(inv[a])) {
                if (r.o[a] < b.lo[a] || r.o[a] > b.hi[a]) return false;
                continue;
            }
            double p = (b.lo[a] - r.o[a]) * inv[a], q = (b.hi[a] - r.o[a]) * inv[a];
            if (p > q) std::swap(p, q);
            lo = std::max(lo, p);
            hi = std::min(hi, q);
            if (hi < lo) return false;
        }
        tNear = lo;
        return true;
    }
    bool shapeHit(int id, const Ray& ray, double tMax, Hit* hit) const {
        const auto& s = prims[id];
        constexpr double tMin = 1e-10;
        double t, u = 0, v = 0;
        if (s.r > 0) {
            Vec oc = ray.o - s.a;
            double b = dot(oc, ray.d), c = length2(oc) - s.r * s.r;
            double discr = b * b - c;
            if (discr < 0) return false;
            double root = std::sqrt(discr), q = -b - std::copysign(root, b);
            double t1 = q, t2 = q == 0 ? -b : c / q;
            if (t1 > t2) std::swap(t1, t2);
            t = t1 > tMin ? t1 : t2;
        } else {
            Vec p = cross(ray.d, s.c);
            double det = dot(s.b, p);
            if (std::abs(det) < 1e-14 * s.area) return false;
            double f = 1 / det;
            Vec d = ray.o - s.a;
            u = f * dot(d, p);
            if (u < 0 || u > 1) return false;
            Vec q = cross(d, s.b);
            v = f * dot(ray.d, q);
            if (v < 0 || u + v > 1) return false;
            t = f * dot(s.c, q);
        }
        if (!(t > tMin && t < tMax)) return false;
        if (!hit) return true;
        hit->p = ray.o + t * ray.d;
        hit->ng = s.r > 0 ? normalize(hit->p - s.a) : s.ng;
        hit->front = dot(ray.d, hit->ng) < 0;
        hit->n = faceNormal(*hit);
        if (s.normalIndex >= 0) {
            const auto& ns = smooth[s.normalIndex];
            Vec nsurf = normalize((1 - u - v) * ns[0] + u * ns[1] + v * ns[2]);
            if (dot(nsurf, hit->n) < 0) nsurf = -nsurf;
            if (dot(nsurf, -ray.d) > 0) hit->n = nsurf;
        }
        hit->u = 0;
        hit->v = 0;
        if (s.uvIndex >= 0) {
            const auto& uv = triangleUVs[s.uvIndex];
            hit->u = (1 - u - v) * uv[0].x + u * uv[1].x + v * uv[2].x;
            hit->v = (1 - u - v) * uv[0].y + u * uv[1].y + v * uv[2].y;
        } else if (s.r > 0 && mats[s.mat].texture) {
            hit->u = .5 + std::atan2(hit->ng.z, hit->ng.x) / (2 * Pi);
            hit->v = .5 + std::asin(std::clamp(hit->ng.y, -1., 1.)) / Pi;
        }
        hit->prim = id;
        hit->mat = s.mat;
        hit->t = t;
        return true;
    }
    template <bool Any>
    bool traverse(const Ray& r, Hit* hit, double maxT) const {
        if (nodes.empty() || maxT <= 0) return false;
        Vec inv = {1 / r.d.x, 1 / r.d.y, 1 / r.d.z};
        double tn;
        if (!boxHit(nodes[0].bounds, r, inv, maxT, tn)) return false;
        // A balanced fallback in buildNode bounds pathological SAH recursion.
        // Use dynamic overflow only when a tree exceeds the small local stack.
        struct Entry {
            int node;
            double nearT;
        };
        std::array<Entry, 96> stack;
        std::vector<Entry> overflow;
        int top = 0;
        auto push = [&](Entry e) {
            if (top < int(stack.size()))
                stack[top] = e;
            else
                overflow.push_back(e);
            ++top;
        };
        push({0, tn});
        bool found = false;
        while (top) {
            --top;
            Entry e;
            if (top < int(stack.size()))
                e = stack[top];
            else {
                e = overflow.back();
                overflow.pop_back();
            }
            if (e.nearT >= maxT) continue;
            const auto& n = nodes[e.node];
            if (n.count) {
                for (int i = 0; i < n.count; ++i) {
                    if (shapeHit(order[n.start + i], r, maxT, hit)) {
                        if constexpr (Any)
                            return true;
                        else {
                            found = true;
                            maxT = hit->t;
                        }
                    }
                }
            } else {
                double a = 0, b = 0;
                bool first = boxHit(nodes[n.left].bounds, r, inv, maxT, a);
                bool second = boxHit(nodes[n.right].bounds, r, inv, maxT, b);
                if (first && second) {
                    if (a < b) {
                        push({n.right, b});
                        push({n.left, a});
                    } else {
                        push({n.left, a});
                        push({n.right, b});
                    }
                } else if (first)
                    push({n.left, a});
                else if (second)
                    push({n.right, b});
            }
        }
        return found;
    }
    static void require(bool ok, const std::string& msg) {
        if (!ok) throw std::runtime_error(msg);
    }
    static double number(std::istream& in) {
        double d;
        require(bool(in >> d) && std::isfinite(d), "expected finite number");
        return d;
    }
    static Vec vec(std::istream& in) {
        double x = number(in), y = number(in), z = number(in);
        return {x, y, z};
    }
    static std::string word(std::istream& in) {
        std::string s;
        require(bool(in >> std::quoted(s)), "expected token");
        return s;
    }
    static void endLine(std::istream& in) {
        std::string extra;
        if (in >> extra) throw std::runtime_error("unexpected token '" + extra + "'");
    }
    int matId(const std::string& s) const {
        auto i = names.find(s);
        require(i != names.end(), "unknown material '" + s + "'");
        return i->second;
    }
    static bool validColor(Vec v, bool hdr) {
        return v.x >= 0 && v.y >= 0 && v.z >= 0 && (hdr || maxComp(v) <= 1);
    }
    void triangle(int m, Vec a, Vec b, Vec c, const std::array<Vec, 3>* normals = nullptr,
                  const std::array<Vec, 3>* uv = nullptr) {
        Prim s;
        s.mat = m;
        s.a = a;
        s.b = b - a;
        s.c = c - a;
        Vec ng = cross(s.b, s.c);
        s.area = .5 * length(ng);
        if (s.area <= 1e-18) return;  // common in triangulated meshes
        s.ng = ng / (2 * s.area);
        s.bounds.include(a);
        s.bounds.include(b);
        s.bounds.include(c);
        if (uv) {
            s.uvIndex = int(triangleUVs.size());
            triangleUVs.push_back(*uv);
        }
        if (normals) {
            s.normalIndex = int(smooth.size());
            smooth.push_back(*normals);
        }
        prims.push_back(s);
    }
    void addQuad(int m, Vec a, Vec u, Vec v) {
        if (mats[m].texture) {
            std::array<Vec, 3> uv1 = {Vec(0, 0, 0), Vec(1, 0, 0), Vec(1, 1, 0)};
            std::array<Vec, 3> uv2 = {Vec(0, 0, 0), Vec(1, 1, 0), Vec(0, 1, 0)};
            triangle(m, a, a + u, a + u + v, nullptr, &uv1);
            triangle(m, a, a + u + v, a + v, nullptr, &uv2);
        } else {
            triangle(m, a, a + u, a + u + v);
            triangle(m, a, a + u + v, a + v);
        }
    }
    void addBox(int m, Vec a, Vec b) {
        Vec d = b - a;
        require(d.x > 0 && d.y > 0 && d.z > 0, "box upper corner must exceed lower corner");
        Vec x{d.x, 0, 0}, y{0, d.y, 0}, z{0, 0, d.z};
        addQuad(m, a, z, y);
        addQuad(m, a + x, y, z);
        addQuad(m, a, x, z);
        addQuad(m, a + y, z, x);
        addQuad(m, a, y, x);
        addQuad(m, a + z, x, y);
    }
    static int objIndex(const std::string& token, int count) {
        require(!token.empty(), "empty OBJ index");
        std::size_t n = 0;
        int i = std::stoi(token, &n);
        require(n == token.size() && i != 0, "invalid OBJ index");
        i = i < 0 ? count + i : i - 1;
        require(i >= 0 && i < count, "OBJ index out of range");
        return i;
    }
    void loadOBJ(const std::filesystem::path& path, int fallback, double factor, Vec shift) {
        require(factor > 0, "OBJ scale must be positive");
        std::ifstream obj(path);
        require(bool(obj), "cannot open OBJ '" + path.string() + "'");
        std::vector<Vec> p, ns, uvs;
        std::string line;
        int ln = 0, material = fallback;
        std::size_t initial = prims.size();
        try {
            while (std::getline(obj, line)) {
                ++ln;
                auto comment = line.find('#');
                if (comment != std::string::npos) line.resize(comment);
                std::istringstream in(line);
                std::string key;
                if (!(in >> key)) continue;
                if (key == "v") {
                    p.push_back(shift + factor * vec(in));
                    continue;
                }
                if (key == "vt") {
                    double u = number(in), v = number(in);
                    uvs.push_back({u, v, 0});
                    continue;
                }
                if (key == "vn") {
                    ns.push_back(normalize(vec(in)));
                    continue;
                }
                if (key == "usemtl") {
                    auto it = names.find(word(in));
                    material = it == names.end() ? fallback : it->second;
                    continue;
                }
                if (key != "f") continue;
                struct Vert {
                    int pos, normal, uv;
                };
                std::vector<Vert> face;
                std::string t;
                while (in >> t) {
                    auto first = t.find('/'), last = t.rfind('/');
                    int i = objIndex(t.substr(0, first), int(p.size())), n = -1, uv = -1;
                    if (first != std::string::npos) {
                        auto uvToken =
                            t.substr(first + 1, last == first ? std::string::npos : last - first - 1);
                        if (!uvToken.empty()) uv = objIndex(uvToken, int(uvs.size()));
                    }
                    if (first != last && last + 1 < t.size())
                        n = objIndex(t.substr(last + 1), int(ns.size()));
                    face.push_back({i, n, uv});
                }
                require(face.size() >= 3, "OBJ face needs at least 3 vertices");
                for (std::size_t i = 1; i + 1 < face.size(); ++i) {
                    Vert a = face[0], b = face[i], c = face[i + 1];
                    std::array<Vec, 3> uv, normals;
                    bool hasNs = a.normal >= 0 && b.normal >= 0 && c.normal >= 0;
                    bool hasUV = a.uv >= 0 && b.uv >= 0 && c.uv >= 0;
                    if (hasNs) normals = {ns[a.normal], ns[b.normal], ns[c.normal]};
                    if (hasUV) uv = {uvs[a.uv], uvs[b.uv], uvs[c.uv]};
                    triangle(material, p[a.pos], p[b.pos], p[c.pos], hasNs ? &normals : nullptr,
                             hasUV ? &uv : nullptr);
                }
            }
            require(prims.size() > initial, "OBJ contains no nondegenerate faces");
        } catch (const std::exception& e) {
            throw std::runtime_error(path.string() + ":" + std::to_string(ln) + ": " + e.what());
        }
    }
    void parseLine(const std::string& key, std::istream& in, const std::filesystem::path& parent) {
        if (key == "camera") {
            eye = vec(in);
            target = vec(in);
            vfov = number(in);
            require(vfov > 0 && vfov < 179, "invalid vertical FOV");
        } else if (key == "up") {
            up = vec(in);
        } else if (key == "sky") {
            sky = vec(in);
            require(validColor(sky, true), "invalid sky RGB");
        } else if (key == "mat") {
            std::string name = word(in), kind = word(in);
            require(!names.count(name), "duplicate material '" + name + "'");
            Material m;
            if (kind == "diffuse")
                m.kind = Kind::Diffuse;
            else if (kind == "metal")
                m.kind = Kind::Metal;
            else if (kind == "glass")
                m.kind = Kind::Glass;
            else if (kind == "mirror")
                m.kind = Kind::Mirror;
            else if (kind == "emit")
                m.kind = Kind::Emit;
            else
                throw std::runtime_error("unknown material kind '" + kind + "'");
            m.color = vec(in);
            require(validColor(m.color, m.kind == Kind::Emit), "RGB outside material range");
            if (m.kind == Kind::Emit) require(lum(m.color) > 0, "emission must have positive luminance");
            if (m.kind == Kind::Metal) {
                m.roughness = number(in);
                require(m.roughness > 0 && m.roughness <= 1, "roughness must be in (0,1]");
            }
            if (m.kind == Kind::Glass) {
                m.ior = number(in);
                require(m.ior > 1, "glass IOR must exceed 1");
            }
            names[name] = int(mats.size());
            mats.push_back(m);
        } else if (key == "texture") {
            auto& m = mats[matId(word(in))];
            auto file = parent / word(in);
            require(m.kind == Kind::Diffuse || m.kind == Kind::Metal,
                    "texture needs diffuse or metal material");
            m.texture = std::make_shared<const TextureImage>(file.string());
        } else if (key == "checker") {
            auto& m = mats[matId(word(in))];
            m.alternate = vec(in);
            m.frequency = number(in);
            require(m.kind == Kind::Diffuse && validColor(m.alternate, false) && m.frequency > 0,
                    "invalid diffuse checker");
        } else {
            int m = matId(word(in));
            if (key == "sphere") {
                Prim s;
                s.mat = m;
                s.a = vec(in);
                s.r = number(in);
                require(s.r > 0, "sphere radius must be positive");
                s.bounds.include(s.a - Vec(s.r));
                s.bounds.include(s.a + Vec(s.r));
                s.area = 4 * Pi * s.r * s.r;
                prims.push_back(s);
            } else if (key == "tri" || key == "quad") {
                Vec a = vec(in), b = vec(in), c = vec(in);
                if (key == "tri")
                    triangle(m, a, b, c);
                else
                    addQuad(m, a, b, c);
            } else if (key == "box") {
                Vec a = vec(in), b = vec(in);
                addBox(m, a, b);
            } else if (key == "obj") {
                auto path = parent / word(in);
                Vec shift;
                double factor = 1;
                in >> std::ws;
                if (!in.eof()) {
                    factor = number(in);
                    shift = vec(in);
                }
                loadOBJ(path, m, factor, shift);
            } else
                throw std::runtime_error("unknown geometry command '" + key + "'");
        }
        endLine(in);
    }

public:
    std::vector<Prim> prims;
    std::vector<Material> mats;
    std::vector<int> lights;
    Vec sky;
    double scale = 1;
    explicit World(const std::string& path) {
        std::ifstream input(path);
        require(bool(input), "cannot open scene '" + path + "'");
        std::string line;
        int ln = 0;
        try {
            while (std::getline(input, line)) {
                ++ln;
                auto hash = line.find('#');
                if (hash != std::string::npos) line.resize(hash);
                std::istringstream in(line);
                std::string key;
                if (in >> key) parseLine(key, in, std::filesystem::path(path).parent_path());
            }
            require(!prims.empty(), "scene contains no geometry");
            forward = normalize(target - eye);
            right = normalize(cross(forward, up));
            viewUp = cross(right, forward);
            require(length2(right) > .99, "invalid camera direction/up vector");
            tangent = std::tan(vfov * Pi / 360);
            order.resize(prims.size());
            std::iota(order.begin(), order.end(), 0);
            nodes.reserve(prims.size() * 2);
            buildNode(0, int(order.size()));
            scale = length(nodes[0].bounds.hi - nodes[0].bounds.lo);
            double power = 0;
            for (int i = 0; i < int(prims.size()); ++i) {
                auto& s = prims[i];
                const auto& m = mats[s.mat];
                if (m.kind == Kind::Emit) {
                    s.lightSlot = int(lights.size());
                    lights.push_back(i);
                    double w = s.area * lum(m.color);
                    lightPMFs.push_back(w);
                    power += w;
                    lightCDF.push_back(power);
                }
            }
            for (auto& d : lightCDF) d /= power;
            for (auto& d : lightPMFs) d /= power;
            if (!lightCDF.empty()) lightCDF.back() = 1;
        } catch (const std::exception& e) {
            throw std::runtime_error(path + ":" + std::to_string(ln) + ": " + e.what());
        }
    }
    bool intersect(const Ray& r, Hit& h, double tMax = std::numeric_limits<double>::infinity()) const {
        return traverse<false>(r, &h, tMax);
    }
    bool occluded(const Ray& r, double tMax) const { return traverse<true>(r, nullptr, tMax); }
    SurfaceSample sampleSurface(int i, RNG& rng) const {
        const auto& s = prims[i];
        double u = rng.uniform(), v = rng.uniform();
        if (s.r > 0) {
            double z = 1 - 2 * u, r = std::sqrt(std::max(0., 1 - z * z)), a = 2 * Pi * v;
            Vec n = {r * std::cos(a), r * std::sin(a), z};
            return {s.a + s.r * n, n};
        }
        double t = std::sqrt(u);
        return {s.a + (t * (1 - v)) * s.b + (t * v) * s.c, s.ng};
    }
    int sampleLight(RNG& rng) const {
        if (lights.empty()) return -1;
        auto it = std::upper_bound(lightCDF.begin(), lightCDF.end(), rng.uniform());
        return lights[std::size_t(it - lightCDF.begin())];
    }
    double lightPmf(int i) const {
        int slot = prims[i].lightSlot;
        return slot < 0 ? 0 : lightPMFs[slot];
    }
    Ray cameraRay(double x, double y, int width, int height) const {
        double sx = tangent * (2 * x - width) / height, sy = tangent * (1 - 2 * y / height);
        return {eye, normalize(forward + sx * right + sy * viewUp)};
    }
};
}  // namespace rt
