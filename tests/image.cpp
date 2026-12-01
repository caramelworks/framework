// tests/image.cpp — unit tests for caramel::image (Image class + BMP/PPM/PNG I/O)
#include <caramel/image/image.hpp>
#include <filesystem>
#include <iostream>
#include <unistd.h>

static int passed = 0;
static int failed = 0;

static void require(bool cond, const char *msg) {
    if (cond) { ++passed; std::cout << "  PASS: " << msg << "\n"; }
    else       { ++failed; std::cerr << "  FAIL: " << msg << "\n"; }
}

using namespace caramel::image;
namespace fs = std::filesystem;

// ---------------------------------------------------------------------------
// Basic Image construction
// ---------------------------------------------------------------------------
static void test_construction() {
    std::cout << "--- Image construction ---\n";

    Image blank;
    require(blank.empty(), "default Image is empty");

    Image red(10, 10, {255, 0, 0, 255});
    require(!red.empty(), "10x10 image not empty");
    require(red.width() == 10 && red.height() == 10, "correct dimensions");
    require(red.at(0, 0).r == 255 && red.at(0, 0).g == 0, "fill pixel is red");
    require(red.at(9, 9).r == 255, "corner pixel is red");
}

// ---------------------------------------------------------------------------
// Pixel access and sampling
// ---------------------------------------------------------------------------
static void test_pixel_access() {
    std::cout << "--- Pixel access ---\n";

    Image img(4, 4, {0, 0, 0, 255});
    img.at(1, 2) = {100, 150, 200, 255};
    require(img.at(1, 2).r == 100, "set/get r");
    require(img.at(1, 2).g == 150, "set/get g");
    require(img.at(1, 2).b == 200, "set/get b");

    // sample() out of bounds returns black
    auto oob = img.sample(-1, 0);
    require(oob.r == 0 && oob.g == 0 && oob.b == 0, "sample oob returns black");
}

// ---------------------------------------------------------------------------
// Transformations
// ---------------------------------------------------------------------------
static void test_resize() {
    std::cout << "--- resize ---\n";

    Image img(10, 10, {200, 100, 50, 255});
    img.resize(20, 5);
    require(img.width() == 20 && img.height() == 5, "resize dimensions");
    // All pixels should still be approximately the same colour
    require(img.at(0, 0).r > 150, "resized pixel colour preserved");
}

static void test_crop() {
    std::cout << "--- crop ---\n";

    Image img(10, 10, {0, 0, 0, 255});
    img.at(3, 3) = {255, 0, 0, 255};
    img.crop(2, 2, 4, 4);
    require(img.width() == 4 && img.height() == 4, "crop dimensions");
    require(img.at(1, 1).r == 255, "cropped region contains original pixel");
}

static void test_grayscale() {
    std::cout << "--- grayscale ---\n";

    Image img(2, 2, {255, 0, 0, 255}); // red
    img.grayscale();
    // Luminance of red: 0.299 * 255 ≈ 76
    require(img.at(0, 0).r == img.at(0, 0).g && img.at(0, 0).g == img.at(0, 0).b,
            "grayscale r == g == b");
    require(img.at(0, 0).r > 50 && img.at(0, 0).r < 100, "grayscale luminance in range");
}

static void test_flip() {
    std::cout << "--- flip ---\n";

    Image img(4, 4, {0, 0, 0, 255});
    img.at(0, 0) = {255, 0, 0, 255}; // top-left red
    img.at(3, 0) = {0, 255, 0, 255}; // top-right green

    Image h = img;
    h.flip_horizontal();
    require(h.at(3, 0).r == 255, "h-flip: red moved to right");
    require(h.at(0, 0).g == 255, "h-flip: green moved to left");

    Image v = img;
    v.flip_vertical();
    require(v.at(0, 3).r == 255, "v-flip: red moved to bottom-left");
    require(v.at(0, 0).r == 0,   "v-flip: top-left no longer red");
}

static void test_rotate() {
    std::cout << "--- rotate_cw ---\n";

    Image img(3, 2, {0, 0, 0, 255});
    img.at(0, 0) = {255, 0, 0, 255}; // top-left

    img.rotate_cw();
    require(img.width() == 2 && img.height() == 3, "rotate_cw swaps dimensions");
    // After 90-degree CW: top-left → top-right
    require(img.at(1, 0).r == 255, "rotated pixel at top-right");
}

static void test_brightness() {
    std::cout << "--- brightness ---\n";

    Image img(2, 2, {100, 100, 100, 255});
    img.brightness(50);
    require(img.at(0, 0).r == 150, "brightness +50");

    Image dark(2, 2, {10, 10, 10, 255});
    dark.brightness(-50);
    require(dark.at(0, 0).r == 0, "brightness -50 clamped to 0");
}

static void test_blur() {
    std::cout << "--- blur ---\n";

    Image img(5, 5, {100, 100, 100, 255});
    img.at(2, 2) = {255, 0, 0, 255}; // bright centre
    img.blur();
    // After blur, centre should be dimmer
    require(img.at(2, 2).r < 255, "blur reduces peak");
    require(img.at(2, 2).r > 100, "blur doesn't eliminate centre");
}

static void test_fit() {
    std::cout << "--- fit ---\n";

    Image img(100, 50, {128, 128, 128, 255});
    img.fit(40, 40);
    require(img.width() == 40 && img.height() == 40, "fit produces exact dimensions");
}

// ---------------------------------------------------------------------------
// BMP encode/decode round-trip
// ---------------------------------------------------------------------------
static void test_bmp_roundtrip() {
    std::cout << "--- BMP round-trip ---\n";

    Image src(8, 8, {0, 0, 0, 255});
    src.at(0, 0) = {255, 0, 0, 255};
    src.at(7, 7) = {0, 0, 255, 255};
    src.at(3, 4) = {0, 255, 0, 255};

    auto bmp = src.encode_bmp();
    require(bmp.size() >= 54, "BMP has at least 54 bytes");
    require(bmp[0] == 'B' && bmp[1] == 'M', "BMP magic bytes");

    Image decoded = decode_bmp(bmp);
    require(decoded.width() == 8 && decoded.height() == 8, "decoded BMP dimensions");
    require(decoded.at(0, 0).r == 255 && decoded.at(0, 0).g == 0, "decoded top-left red");
    require(decoded.at(7, 7).b == 255, "decoded bottom-right blue");
    require(decoded.at(3, 4).g == 255, "decoded middle green");
}

// ---------------------------------------------------------------------------
// PPM encode
// ---------------------------------------------------------------------------
static void test_ppm_encode() {
    std::cout << "--- PPM encode ---\n";

    Image src(2, 2, {128, 64, 32, 255});
    auto ppm = src.encode_ppm();
    require(!ppm.empty(), "PPM data not empty");
    // PPM header starts with P6
    require(ppm[0] == 'P' && ppm[1] == '6', "PPM magic P6");
}

// ---------------------------------------------------------------------------
// File save/load round-trip (using temp dir)
// ---------------------------------------------------------------------------
static void test_file_roundtrip() {
    std::cout << "--- File save/load (BMP) ---\n";

    char tmp[] = "/tmp/caramel_image_testXXXXXX";
    int fd = mkstemp(tmp);
    if (fd < 0) { std::cerr << "  SKIP: cannot create temp file\n"; return; }
    close(fd);
    fs::path path = std::string(tmp) + ".bmp";
    ::rename(tmp, path.c_str());

    Image src(16, 16, {200, 100, 50, 255});
    src.at(0, 0) = {10, 20, 30, 255};
    src.save(path);

    Image loaded = load(path);
    require(loaded.width() == 16 && loaded.height() == 16, "loaded dimensions match");
    require(loaded.at(0, 0).r == 10, "loaded pixel r");
    require(loaded.at(0, 0).g == 20, "loaded pixel g");
    require(loaded.at(0, 0).b == 30, "loaded pixel b");
    fs::remove(path);
}

#ifdef CARAMEL_IMAGE_PNG
// ---------------------------------------------------------------------------
// PNG encode/decode round-trip
// ---------------------------------------------------------------------------
static void test_png_roundtrip() {
    std::cout << "--- PNG round-trip ---\n";

    Image src(16, 16, {0, 0, 0, 255});
    src.at(0, 0) = {255, 0, 0, 255};
    src.at(15, 15) = {0, 255, 0, 128}; // semi-transparent green

    auto png = src.encode_png();
    require(png.size() > 8, "PNG has data");
    // PNG signature: \x89PNG
    require(png[0] == 0x89 && png[1] == 'P' && png[2] == 'N' && png[3] == 'G', "PNG signature");

    Image decoded = decode_png(png);
    require(decoded.width() == 16 && decoded.height() == 16, "decoded PNG dimensions");
    require(decoded.at(0, 0).r == 255, "decoded PNG top-left red");
    require(decoded.at(15, 15).g == 255, "decoded PNG bottom-right green");
    require(decoded.at(15, 15).a == 128, "decoded PNG alpha preserved");
}
#endif

// ---------------------------------------------------------------------------
// make() factory
// ---------------------------------------------------------------------------
static void test_make() {
    std::cout << "--- make ---\n";

    auto img = make(5, 5, {30, 60, 90, 255});
    require(img.width() == 5 && img.height() == 5, "make dimensions");
    require(img.at(0, 0).r == 30, "make fill r");
    require(img.at(0, 0).g == 60, "make fill g");
}

int main() {
    test_construction();
    test_pixel_access();
    test_resize();
    test_crop();
    test_grayscale();
    test_flip();
    test_rotate();
    test_brightness();
    test_blur();
    test_fit();
    test_bmp_roundtrip();
    test_ppm_encode();
    test_file_roundtrip();
#ifdef CARAMEL_IMAGE_PNG
    test_png_roundtrip();
#endif
    test_make();

    std::cout << "\nResult: " << passed << " passed, " << failed << " failed\n";
#ifdef CARAMEL_IMAGE_PNG
    std::cout << "(PNG support: enabled)\n";
#else
    std::cout << "(PNG support: disabled — libpng not found)\n";
#endif
    return failed == 0 ? 0 : 1;
}
