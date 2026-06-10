// color_analyzer.cpp
// Pixel-level image color-breakdown tool.
// Reads an image (PNG/JPG/BMP/...), classifies every pixel into one of 11
// named color categories, and emits a percentage breakdown as a console
// bar chart plus a standalone SVG chart.
//
// Build:  g++ -O2 -std=c++17 color_analyzer.cpp -o color_analyzer
// Usage:  ./color_analyzer <image-file> [output-chart.svg]

#define STB_IMAGE_IMPLEMENTATION
#include "stb_image.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

// ----- The 11 fixed categories -------------------------------------------------
enum Category {
    WHITE = 0, BLACK, RED, GREEN, YELLOW, BLUE,
    BROWN, PURPLE, PINK, ORANGE, GRAY, NUM_CATS
};

static const char* CAT_NAME[NUM_CATS] = {
    "White", "Black", "Red", "Green", "Yellow", "Blue",
    "Brown", "Purple", "Pink", "Orange", "Gray"
};

// A representative swatch color per category, used to paint the SVG bars.
static const char* CAT_SWATCH[NUM_CATS] = {
    "#f5f5f5", "#1a1a1a", "#e53935", "#43a047", "#fdd835", "#1e88e5",
    "#8d6e63", "#8e24aa", "#ec407a", "#fb8c00", "#9e9e9e"
};

// ----- RGB -> HSV --------------------------------------------------------------
// h in [0,360), s in [0,1], v in [0,1]
struct HSV { double h, s, v; };

static HSV rgb_to_hsv(int r, int g, int b) {
    double rf = r / 255.0, gf = g / 255.0, bf = b / 255.0;
    double mx = std::max({rf, gf, bf});
    double mn = std::min({rf, gf, bf});
    double d  = mx - mn;

    double h = 0.0;
    if (d > 1e-9) {
        if (mx == rf)      h = 60.0 * (std::fmod((gf - bf) / d, 6.0));
        else if (mx == gf) h = 60.0 * ((bf - rf) / d + 2.0);
        else               h = 60.0 * ((rf - gf) / d + 4.0);
    }
    if (h < 0) h += 360.0;

    double s = (mx <= 1e-9) ? 0.0 : d / mx;
    double v = mx;
    return {h, s, v};
}

// ----- The classifier ----------------------------------------------------------
// Heuristic decision tree. Order matters: achromatic checks first (they gate the
// hue logic), then the two "shaped" categories (brown = dark/muted orange, pink =
// light/desaturated red-magenta), then the plain hue bands.
static Category classify(int r, int g, int b) {
    HSV c = rgb_to_hsv(r, g, b);
    double H = c.h, S = c.s, V = c.v;

    // --- achromatic axis ---
    if (V < 0.20) return BLACK;                 // very dark -> black (regardless of hue)
    if (S < 0.12) {                             // very little color
        if (V > 0.80) return WHITE;
        return GRAY;                            // mid/low value, no chroma
    }

    // --- brown: darkened or muted orange/red-orange ---
    // Brown lives in the orange hue band but at lower brightness / lower saturation
    // than a "true" orange. (saddlebrown, chocolate, tan-ish darks land here.)
    if (H >= 10.0 && H < 50.0) {
        if (V < 0.60) return BROWN;             // dark orange = brown
        if (V < 0.78 && S < 0.70) return BROWN; // muted mid orange = brown
    }

    // --- pink: light / low-saturation red & magenta ---
    if ((H >= 330.0 || H < 12.0) && V > 0.70 && S < 0.55) return PINK;
    if (H >= 290.0 && H < 345.0 && V > 0.65 && S < 0.65) return PINK;

    // --- plain hue bands ---
    if (H < 15.0  || H >= 345.0) return RED;
    if (H < 45.0)               return ORANGE;
    if (H < 70.0)               return YELLOW;
    if (H < 165.0)              return GREEN;
    if (H < 255.0)              return BLUE;     // cyan folds into blue (no cyan cat)
    if (H < 290.0)              return PURPLE;
    // 290..345 magenta/fuchsia: bright -> pink, dark -> purple
    return (V > 0.55) ? PINK : PURPLE;
}

// ----- chart output ------------------------------------------------------------
static void print_console_chart(const std::array<long long, NUM_CATS>& counts,
                                 long long total) {
    // sort categories by count, descending
    std::vector<int> order(NUM_CATS);
    for (int i = 0; i < NUM_CATS; ++i) order[i] = i;
    std::sort(order.begin(), order.end(),
              [&](int a, int b){ return counts[a] > counts[b]; });

    std::cout << "\nColor breakdown (" << total << " pixels analyzed)\n";
    std::cout << "------------------------------------------------------------\n";
    for (int idx : order) {
        double pct = total ? (100.0 * counts[idx] / total) : 0.0;
        int bars = static_cast<int>(pct / 2.0 + 0.5);   // 1 block per 2%
        std::cout << std::left << std::setw(8) << CAT_NAME[idx]
                  << std::right << std::setw(6) << std::fixed
                  << std::setprecision(2) << pct << "%  "
                  << std::string(bars, '#') << "\n";
    }
    std::cout << "------------------------------------------------------------\n";
}

static void write_svg_chart(const std::string& path,
                            const std::array<long long, NUM_CATS>& counts,
                            long long total) {
    std::vector<int> order(NUM_CATS);
    for (int i = 0; i < NUM_CATS; ++i) order[i] = i;
    std::sort(order.begin(), order.end(),
              [&](int a, int b){ return counts[a] > counts[b]; });

    const int W = 720, rowH = 40, padTop = 60, padL = 90, padR = 60;
    const int barMax = W - padL - padR;
    const int H = padTop + NUM_CATS * rowH + 30;

    std::ostringstream s;
    s << "<svg xmlns='http://www.w3.org/2000/svg' width='" << W << "' height='"
      << H << "' font-family='Segoe UI, Helvetica, Arial, sans-serif'>\n";
    s << "<rect width='100%' height='100%' fill='#ffffff'/>\n";
    s << "<text x='" << padL << "' y='34' font-size='22' font-weight='700' "
         "fill='#222'>Color Breakdown</text>\n";
    s << "<text x='" << padL << "' y='52' font-size='12' fill='#777'>"
      << total << " pixels analyzed</text>\n";

    int row = 0;
    for (int idx : order) {
        double pct = total ? (100.0 * counts[idx] / total) : 0.0;
        int y = padTop + row * rowH;
        int w = static_cast<int>(barMax * pct / 100.0 + 0.5);
        if (w < 1 && pct > 0) w = 1;

        s << "<text x='" << (padL - 10) << "' y='" << (y + 22)
          << "' font-size='13' text-anchor='end' fill='#333'>"
          << CAT_NAME[idx] << "</text>\n";
        s << "<rect x='" << padL << "' y='" << y << "' width='" << barMax
          << "' height='26' rx='4' fill='#eee'/>\n";
        s << "<rect x='" << padL << "' y='" << y << "' width='" << w
          << "' height='26' rx='4' fill='" << CAT_SWATCH[idx]
          << "' stroke='#0002'/>\n";
        s << "<text x='" << (padL + w + 8) << "' y='" << (y + 19)
          << "' font-size='13' fill='#333'>" << std::fixed
          << std::setprecision(2) << pct << "%</text>\n";
        ++row;
    }
    s << "</svg>\n";

    std::ofstream f(path);
    f << s.str();
}

// ----- main --------------------------------------------------------------------
int main(int argc, char** argv) {
    if (argc < 2) {
        std::cerr << "Usage: " << argv[0]
                  << " <image-file> [output-chart.svg]\n";
        return 1;
    }
    std::string inPath  = argv[1];
    std::string outPath = (argc >= 3) ? argv[2] : "color_breakdown.svg";

    int w, h, channels;
    // force 4 channels (RGBA) so we can read alpha consistently
    unsigned char* data = stbi_load(inPath.c_str(), &w, &h, &channels, 4);
    if (!data) {
        std::cerr << "Error: could not load image '" << inPath << "': "
                  << stbi_failure_reason() << "\n";
        return 2;
    }

    std::array<long long, NUM_CATS> counts{};
    counts.fill(0);
    long long total = 0;

    for (int i = 0; i < w * h; ++i) {
        int r = data[i * 4 + 0];
        int g = data[i * 4 + 1];
        int b = data[i * 4 + 2];
        int a = data[i * 4 + 3];
        if (a < 16) continue;            // skip (near-)transparent pixels
        counts[classify(r, g, b)]++;
        ++total;
    }
    stbi_image_free(data);

    std::cout << "Image: " << inPath << "  (" << w << " x " << h << ")\n";
    if (total == 0) {
        std::cout << "No opaque pixels to analyze.\n";
        return 0;
    }

    print_console_chart(counts, total);
    write_svg_chart(outPath, counts, total);
    std::cout << "\nSVG chart written to: " << outPath << "\n";
    return 0;
}
