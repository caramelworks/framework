// caramel/image/image.hpp — Image processing utilities
//
// Provides:
//   - Image: in-memory RGBA pixel buffer with format, width, height
//   - Encode/decode: PNG (via libpng), BMP (pure C++, no deps), PPM (pure C++)
//   - Transformations: resize (bilinear), crop, flip, rotate_90, grayscale,
//     brightness, contrast, blur (3x3 box)
//   - Fluent builder API (like Intervention Image in Laravel)
//
// Dependencies:
//   - PNG support requires libpng (find_package(PNG) in CMakeLists.txt)
//   - BMP and PPM support are dependency-free
//
// Usage:
//   auto img = caramel::image::load("photo.png");
//   img.resize(400, 300).grayscale().save("thumb.png");
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

// Optional PNG support
#if __has_include(<png.h>)
#  include <png.h>
#  define CARAMEL_IMAGE_PNG 1
#endif

namespace caramel::image {

// ===========================================================================
// Pixel and channel types
// ===========================================================================
struct Pixel {
    uint8_t r = 0, g = 0, b = 0, a = 255;
};

inline Pixel lerp(Pixel a, Pixel b, float t) {
    auto mix = [t](uint8_t x, uint8_t y) -> uint8_t {
        return static_cast<uint8_t>(x + (y - x) * t);
    };
    return {mix(a.r, b.r), mix(a.g, b.g), mix(a.b, b.b), mix(a.a, b.a)};
}

// ===========================================================================
// Image — RGBA pixel buffer with fluent API
// ===========================================================================
class Image {
public:
    Image() = default;
    Image(int width, int height, Pixel fill = {})
        : width_(width), height_(height),
          pixels_(static_cast<std::size_t>(width) * height, fill) {}

    int width()  const { return width_; }
    int height() const { return height_; }
    bool empty() const { return pixels_.empty(); }

    Pixel &at(int x, int y) {
        return pixels_[static_cast<std::size_t>(y) * width_ + x];
    }
    const Pixel &at(int x, int y) const {
        return pixels_[static_cast<std::size_t>(y) * width_ + x];
    }

    // Clamp-safe accessor (returns black for out-of-bounds)
    Pixel sample(int x, int y) const {
        if (x < 0 || y < 0 || x >= width_ || y >= height_) return {};
        return at(x, y);
    }

    // Bilinear sample at fractional coordinates [0, width-1] x [0, height-1]
    Pixel sample_bilinear(float fx, float fy) const {
        int x0 = static_cast<int>(fx), y0 = static_cast<int>(fy);
        float tx = fx - x0, ty = fy - y0;
        auto p00 = sample(x0,     y0);
        auto p10 = sample(x0 + 1, y0);
        auto p01 = sample(x0,     y0 + 1);
        auto p11 = sample(x0 + 1, y0 + 1);
        return lerp(lerp(p00, p10, tx), lerp(p01, p11, tx), ty);
    }

    const std::vector<Pixel> &pixels() const { return pixels_; }

    // -----------------------------------------------------------------------
    // Transformations (return *this for chaining)
    // -----------------------------------------------------------------------

    // Resize with bilinear interpolation
    Image &resize(int new_w, int new_h) {
        if (new_w == width_ && new_h == height_) return *this;
        Image result(new_w, new_h);
        float sx = static_cast<float>(width_  - 1) / std::max(1, new_w - 1);
        float sy = static_cast<float>(height_ - 1) / std::max(1, new_h - 1);
        for (int y = 0; y < new_h; ++y)
            for (int x = 0; x < new_w; ++x)
                result.at(x, y) = sample_bilinear(x * sx, y * sy);
        *this = std::move(result);
        return *this;
    }

    // Crop to rectangle; clamps to image bounds
    Image &crop(int x, int y, int w, int h) {
        x = std::clamp(x, 0, width_  - 1);
        y = std::clamp(y, 0, height_ - 1);
        w = std::min(w, width_  - x);
        h = std::min(h, height_ - y);
        Image result(w, h);
        for (int row = 0; row < h; ++row)
            for (int col = 0; col < w; ++col)
                result.at(col, row) = at(x + col, y + row);
        *this = std::move(result);
        return *this;
    }

    // Fit: resize preserving aspect ratio, then centre-crop to exact size
    Image &fit(int new_w, int new_h) {
        float ratio_w = static_cast<float>(new_w) / width_;
        float ratio_h = static_cast<float>(new_h) / height_;
        float ratio   = std::max(ratio_w, ratio_h);
        int   scaled_w = static_cast<int>(std::round(width_  * ratio));
        int   scaled_h = static_cast<int>(std::round(height_ * ratio));
        resize(scaled_w, scaled_h);
        int off_x = (scaled_w - new_w) / 2;
        int off_y = (scaled_h - new_h) / 2;
        crop(off_x, off_y, new_w, new_h);
        return *this;
    }

    // Convert to greyscale (luminance-weighted)
    Image &grayscale() {
        for (auto &p : pixels_) {
            uint8_t lum = static_cast<uint8_t>(0.299f * p.r + 0.587f * p.g + 0.114f * p.b);
            p.r = p.g = p.b = lum;
        }
        return *this;
    }

    // Flip horizontally
    Image &flip_horizontal() {
        for (int y = 0; y < height_; ++y)
            for (int x = 0; x < width_ / 2; ++x)
                std::swap(at(x, y), at(width_ - 1 - x, y));
        return *this;
    }

    // Flip vertically
    Image &flip_vertical() {
        for (int y = 0; y < height_ / 2; ++y)
            for (int x = 0; x < width_; ++x)
                std::swap(at(x, y), at(x, height_ - 1 - y));
        return *this;
    }

    // Rotate 90 degrees clockwise
    Image &rotate_cw() {
        Image result(height_, width_);
        for (int y = 0; y < height_; ++y)
            for (int x = 0; x < width_; ++x)
                result.at(height_ - 1 - y, x) = at(x, y);
        *this = std::move(result);
        return *this;
    }

    // Brightness adjustment: delta in [-255, 255]
    Image &brightness(int delta) {
        for (auto &p : pixels_) {
            p.r = static_cast<uint8_t>(std::clamp(p.r + delta, 0, 255));
            p.g = static_cast<uint8_t>(std::clamp(p.g + delta, 0, 255));
            p.b = static_cast<uint8_t>(std::clamp(p.b + delta, 0, 255));
        }
        return *this;
    }

    // Contrast adjustment: factor > 1 increases contrast, < 1 reduces
    Image &contrast(float factor) {
        for (auto &p : pixels_) {
            auto adj = [factor](uint8_t v) -> uint8_t {
                float f = (v / 255.0f - 0.5f) * factor + 0.5f;
                return static_cast<uint8_t>(std::clamp(static_cast<int>(f * 255), 0, 255));
            };
            p.r = adj(p.r); p.g = adj(p.g); p.b = adj(p.b);
        }
        return *this;
    }

    // 3x3 box blur (applied once)
    Image &blur() {
        Image result(width_, height_);
        for (int y = 0; y < height_; ++y) {
            for (int x = 0; x < width_; ++x) {
                int r = 0, g = 0, b = 0, a = 0, n = 0;
                for (int dy = -1; dy <= 1; ++dy) {
                    for (int dx = -1; dx <= 1; ++dx) {
                        int nx = x + dx, ny = y + dy;
                        if (nx < 0 || ny < 0 || nx >= width_ || ny >= height_) continue;
                        const auto &p = at(nx, ny);
                        r += p.r; g += p.g; b += p.b; a += p.a; ++n;
                    }
                }
                result.at(x, y) = {
                    static_cast<uint8_t>(r / n), static_cast<uint8_t>(g / n),
                    static_cast<uint8_t>(b / n), static_cast<uint8_t>(a / n)
                };
            }
        }
        *this = std::move(result);
        return *this;
    }

    // -----------------------------------------------------------------------
    // Encode to raw byte formats
    // -----------------------------------------------------------------------

    // Encode as PPM (Portable Pixmap, RGB, no alpha) — no dependencies
    std::vector<uint8_t> encode_ppm() const {
        std::string header = "P6\n" + std::to_string(width_) + " " +
                              std::to_string(height_) + "\n255\n";
        std::vector<uint8_t> out(header.begin(), header.end());
        out.reserve(out.size() + static_cast<std::size_t>(width_) * height_ * 3);
        for (const auto &p : pixels_) { out.push_back(p.r); out.push_back(p.g); out.push_back(p.b); }
        return out;
    }

    // Encode as BMP (24-bit RGB, no alpha) — pure C++, no external deps
    std::vector<uint8_t> encode_bmp() const {
        // BMP file layout: file header (14) + DIB header (40) + pixel data
        int row_bytes = (width_ * 3 + 3) & ~3; // padded to 4 bytes
        int data_size = row_bytes * height_;
        int file_size = 14 + 40 + data_size;

        std::vector<uint8_t> out(static_cast<std::size_t>(file_size), 0);
        auto w16 = [&](int off, uint16_t v) {
            out[off] = v & 0xFF; out[off+1] = (v >> 8) & 0xFF;
        };
        auto w32 = [&](int off, uint32_t v) {
            out[off]=v&0xFF; out[off+1]=(v>>8)&0xFF;
            out[off+2]=(v>>16)&0xFF; out[off+3]=(v>>24)&0xFF;
        };
        // File header
        out[0] = 'B'; out[1] = 'M';
        w32(2, file_size);
        w32(10, 54); // pixel data offset
        // DIB header (BITMAPINFOHEADER)
        w32(14, 40);           // header size
        w32(18, width_);
        w32(22, -height_);     // negative = top-down
        w16(26, 1);            // color planes
        w16(28, 24);           // bits per pixel
        w32(34, data_size);
        // Pixel data: BGR (BMP uses BGR)
        int base = 54;
        for (int y = 0; y < height_; ++y) {
            for (int x = 0; x < width_; ++x) {
                const auto &p = at(x, y);
                int off = base + y * row_bytes + x * 3;
                out[off] = p.b; out[off+1] = p.g; out[off+2] = p.r;
            }
        }
        return out;
    }

#ifdef CARAMEL_IMAGE_PNG
    // Encode as PNG using libpng
    std::vector<uint8_t> encode_png() const {
        std::vector<uint8_t> out;
        png_structp png  = png_create_write_struct(PNG_LIBPNG_VER_STRING, nullptr, nullptr, nullptr);
        png_infop   info = png_create_info_struct(png);
        if (!png || !info) throw std::runtime_error("Image: png_create failed");
        if (setjmp(png_jmpbuf(png))) {
            png_destroy_write_struct(&png, &info);
            throw std::runtime_error("Image: PNG encode error");
        }
        // Write to vector via custom write function
        png_set_write_fn(png, &out,
            [](png_structp png_ptr, png_bytep data, png_size_t length) {
                auto *buf = static_cast<std::vector<uint8_t>*>(png_get_io_ptr(png_ptr));
                buf->insert(buf->end(), data, data + length);
            },
            [](png_structp) {});
        png_set_IHDR(png, info, width_, height_, 8, PNG_COLOR_TYPE_RGBA,
                     PNG_INTERLACE_NONE, PNG_COMPRESSION_TYPE_DEFAULT, PNG_FILTER_TYPE_DEFAULT);
        png_write_info(png, info);
        // Write row data
        std::vector<uint8_t> row(static_cast<std::size_t>(width_) * 4);
        for (int y = 0; y < height_; ++y) {
            for (int x = 0; x < width_; ++x) {
                const auto &p = at(x, y);
                std::size_t base = static_cast<std::size_t>(x) * 4;
                row[base] = p.r; row[base+1] = p.g;
                row[base+2] = p.b; row[base+3] = p.a;
            }
            png_write_row(png, row.data());
        }
        png_write_end(png, nullptr);
        png_destroy_write_struct(&png, &info);
        return out;
    }
#endif

    // -----------------------------------------------------------------------
    // Save to file (format detected from extension)
    // -----------------------------------------------------------------------
    void save(const std::filesystem::path &path) const {
        std::string ext = path.extension().string();
        std::transform(ext.begin(), ext.end(), ext.begin(), ::tolower);
        std::vector<uint8_t> data;
#ifdef CARAMEL_IMAGE_PNG
        if (ext == ".png") data = encode_png();
        else
#endif
        if (ext == ".ppm") data = encode_ppm();
        else if (ext == ".bmp") data = encode_bmp();
        else throw std::runtime_error("Image: unsupported format '" + ext + "'");

        std::ofstream f(path, std::ios::binary);
        if (!f) throw std::runtime_error("Image: cannot open file for writing: " + path.string());
        f.write(reinterpret_cast<const char *>(data.data()), static_cast<std::streamsize>(data.size()));
    }

private:
    int width_ = 0, height_ = 0;
    std::vector<Pixel> pixels_;
};

// ===========================================================================
// Decode from raw byte formats
// ===========================================================================

// Decode BMP (24-bit RGB, top-down or bottom-up)
inline Image decode_bmp(const std::vector<uint8_t> &data) {
    if (data.size() < 54) throw std::runtime_error("Image: BMP too small");
    if (data[0] != 'B' || data[1] != 'M') throw std::runtime_error("Image: not a BMP");
    auto r32 = [&](int off) -> int32_t {
        return static_cast<int32_t>(data[off] | (data[off+1] << 8) | (data[off+2] << 16) | (data[off+3] << 24));
    };
    auto r16 = [&](int off) -> int16_t {
        return static_cast<int16_t>(data[off] | (data[off+1] << 8));
    };
    int pixel_offset = r32(10);
    int width  = r32(18);
    int height = r32(22); // negative = top-down
    bool flip  = height > 0; // positive height = bottom-up
    height     = std::abs(height);
    int bpp    = r16(28);
    if (bpp != 24 && bpp != 32) throw std::runtime_error("Image: only 24/32-bit BMP supported");
    int row_bytes = (width * (bpp / 8) + 3) & ~3;
    if (static_cast<int>(data.size()) < pixel_offset + row_bytes * height)
        throw std::runtime_error("Image: BMP data truncated");
    Image img(width, height);
    for (int y = 0; y < height; ++y) {
        int src_y = flip ? (height - 1 - y) : y;
        int row_off = pixel_offset + src_y * row_bytes;
        for (int x = 0; x < width; ++x) {
            int off = row_off + x * (bpp / 8);
            uint8_t b = data[off], g = data[off+1], r = data[off+2];
            uint8_t a = (bpp == 32) ? data[off+3] : 255;
            img.at(x, y) = {r, g, b, a};
        }
    }
    return img;
}

#ifdef CARAMEL_IMAGE_PNG
// Decode PNG using libpng
inline Image decode_png(const std::vector<uint8_t> &data) {
    if (data.size() < 8 || png_sig_cmp(data.data(), 0, 8) != 0)
        throw std::runtime_error("Image: not a PNG");
    png_structp png  = png_create_read_struct(PNG_LIBPNG_VER_STRING, nullptr, nullptr, nullptr);
    png_infop   info = png_create_info_struct(png);
    if (!png || !info) throw std::runtime_error("Image: png_create_read failed");
    if (setjmp(png_jmpbuf(png))) {
        png_destroy_read_struct(&png, &info, nullptr);
        throw std::runtime_error("Image: PNG decode error");
    }
    // Set up memory source
    struct ReadState { const uint8_t *ptr; std::size_t pos; };
    ReadState state{data.data(), 0};
    png_set_read_fn(png, &state, [](png_structp png_ptr, png_bytep out, png_size_t len) {
        auto *s = static_cast<ReadState *>(png_get_io_ptr(png_ptr));
        std::memcpy(out, s->ptr + s->pos, len);
        s->pos += len;
    });
    png_read_info(png, info);
    int width  = static_cast<int>(png_get_image_width(png, info));
    int height = static_cast<int>(png_get_image_height(png, info));
    // Normalize to 8-bit RGBA
    png_set_strip_16(png);
    png_set_packing(png);
    if (png_get_color_type(png, info) == PNG_COLOR_TYPE_PALETTE)
        png_set_palette_to_rgb(png);
    if (png_get_valid(png, info, PNG_INFO_tRNS))
        png_set_tRNS_to_alpha(png);
    if (png_get_color_type(png, info) == PNG_COLOR_TYPE_GRAY ||
        png_get_color_type(png, info) == PNG_COLOR_TYPE_GRAY_ALPHA)
        png_set_gray_to_rgb(png);
    png_set_filler(png, 0xFF, PNG_FILLER_AFTER); // add alpha if missing
    png_read_update_info(png, info);

    Image img(width, height);
    std::vector<png_bytep> rows(height);
    std::vector<std::vector<uint8_t>> row_data(height);
    for (int y = 0; y < height; ++y) {
        row_data[y].resize(static_cast<std::size_t>(width) * 4);
        rows[y] = row_data[y].data();
    }
    png_read_image(png, rows.data());
    png_destroy_read_struct(&png, &info, nullptr);

    for (int y = 0; y < height; ++y)
        for (int x = 0; x < width; ++x) {
            uint8_t *p = rows[y] + x * 4;
            img.at(x, y) = {p[0], p[1], p[2], p[3]};
        }
    return img;
}
#endif

// ===========================================================================
// load / make helpers (Laravel-style factory functions)
// ===========================================================================

// Make a solid-colour image
inline Image make(int width, int height, Pixel fill = {0, 0, 0, 255}) {
    return Image(width, height, fill);
}

// Load from file — format detected by extension
inline Image load(const std::filesystem::path &path) {
    std::ifstream f(path, std::ios::binary);
    if (!f) throw std::runtime_error("Image: cannot open: " + path.string());
    std::vector<uint8_t> data((std::istreambuf_iterator<char>(f)), {});

    std::string ext = path.extension().string();
    std::transform(ext.begin(), ext.end(), ext.begin(), ::tolower);

#ifdef CARAMEL_IMAGE_PNG
    if (ext == ".png") return decode_png(data);
#endif
    if (ext == ".bmp") return decode_bmp(data);
    throw std::runtime_error("Image: unsupported format '" + ext + "'");
}

// Load from raw bytes (auto-detect by signature)
inline Image load(const std::vector<uint8_t> &data) {
    if (data.size() >= 2 && data[0] == 'B' && data[1] == 'M')
        return decode_bmp(data);
#ifdef CARAMEL_IMAGE_PNG
    if (data.size() >= 8 && png_sig_cmp(data.data(), 0, 8) == 0)
        return decode_png(data);
#endif
    throw std::runtime_error("Image: unrecognised format");
}

} // namespace caramel::image
