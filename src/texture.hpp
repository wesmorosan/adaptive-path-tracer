#pragma once
// Base color textures, read from binary PPM files so that no image library is needed.

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <fstream>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

namespace rt {

// A portable, bilinear base-color map. Texture bytes use sRGB; interpolation
// happens in linear light. OBJ uses the lower-left UV convention; PPM starts
// with the upper image row. Addressing repeats in both directions.
struct TextureImage {
    int width = 0, height = 0;
    std::vector<unsigned char> data;
    std::array<double, 256> linear{};

    explicit TextureImage(const std::string& path) {
        std::ifstream in(path, std::ios::binary);
        if (!in) throw std::runtime_error("Cannot open texture " + path);
        auto token = [&]() {
            std::string result;
            for (;;) {
                in >> std::ws;
                if (in.peek() != '#') break;
                in.ignore(std::numeric_limits<std::streamsize>::max(), '\n');
            }
            in >> result;
            return result;
        };
        if (token() != "P6") throw std::runtime_error("Expected a binary P6 texture: " + path);
        width = std::stoi(token());
        height = std::stoi(token());
        if (width <= 0 || height <= 0 || width > 32768 || height > 32768 || token() != "255")
            throw std::runtime_error("Invalid P6 texture dimensions or range: " + path);
        const int delimiter = in.get();
        if (delimiter == '\r' && in.peek() == '\n') in.get();
        if (delimiter == EOF || !std::isspace(static_cast<unsigned char>(delimiter)))
            throw std::runtime_error("Invalid P6 texture header: " + path);
        data.resize(size_t(width) * size_t(height) * 3);
        if (!in.read(reinterpret_cast<char*>(data.data()), std::streamsize(data.size())))
            throw std::runtime_error("Truncated P6 texture: " + path);
        for (size_t i = 0; i < linear.size(); ++i) {
            const double s = i / 255.0;
            linear[i] = s <= .04045 ? s / 12.92 : std::pow((s + .055) / 1.055, 2.4);
        }
    }

    std::array<double, 3> sample(double u, double v) const {
        const double x = (u - std::floor(u)) * width - .5;
        const double y = (1.0 - (v - std::floor(v))) * height - .5;
        const int i = int(std::floor(x)), j = int(std::floor(y));
        const double fx = x - i, fy = y - j;
        std::array<double, 3> rgb{};
        for (int dy = 0; dy < 2; ++dy) {
            for (int dx = 0; dx < 2; ++dx) {
                const int ix = (i + dx + width) % width;
                const int iy = (j + dy + height) % height;
                const auto k = 3 * (size_t(iy) * width + ix);
                const double w = (dx ? fx : 1 - fx) * (dy ? fy : 1 - fy);
                for (int c = 0; c < 3; ++c) rgb[c] += w * linear[data[k + c]];
            }
        }
        return rgb;
    }
};

}  // namespace rt
