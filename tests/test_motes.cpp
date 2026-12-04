#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "doctest.h"

#include "motes/motes.hpp"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <initializer_list>
#include <random>
#include <string>
#include <vector>

using namespace motes;

namespace {

// A mask built from ASCII rows: '#' is foreground, anything else is background. Keeps its own
// pixel buffer, so hold the object alive while the Mask view is in use.
struct AsciiMask {
  std::vector<std::uint8_t> pixels;
  int width = 0;
  int height = 0;
  Mask mask() const { return Mask{pixels.data(), width, height}; }
};

AsciiMask make(std::initializer_list<const char*> rows) {
  AsciiMask m;
  m.height = static_cast<int>(rows.size());
  m.width = (m.height > 0) ? static_cast<int>(std::strlen(*rows.begin())) : 0;
  m.pixels.reserve(static_cast<std::size_t>(m.width) * static_cast<std::size_t>(m.height));
  for (const char* row : rows) {
    for (int x = 0; x < m.width; ++x) {
      m.pixels.push_back(row[x] == '#' ? std::uint8_t{255} : std::uint8_t{0});
    }
  }
  return m;
}

// Field-wise blob comparison (centroids within a tiny epsilon).
bool same_blobs(const std::vector<Blob>& a, const std::vector<Blob>& b) {
  if (a.size() != b.size()) return false;
  for (std::size_t i = 0; i < a.size(); ++i) {
    if (a[i].label != b[i].label) return false;
    if (a[i].min_x != b[i].min_x || a[i].max_x != b[i].max_x) return false;
    if (a[i].min_y != b[i].min_y || a[i].max_y != b[i].max_y) return false;
    if (a[i].area != b[i].area) return false;
    if (std::abs(a[i].centroid_x - b[i].centroid_x) > 1e-9) return false;
    if (std::abs(a[i].centroid_y - b[i].centroid_y) > 1e-9) return false;
    if (std::abs(a[i].orientation - b[i].orientation) > 1e-9) return false;
    if (std::abs(a[i].elongation - b[i].elongation) > 1e-9) return false;
  }
  return true;
}

// The oracle's blobs with those under `min_area` removed and the rest renumbered: an independent
// statement of what the filter should do.
std::vector<Blob> reference_filtered(const Mask& mask, Connectivity conn, int min_area) {
  std::vector<Blob> out;
  for (Blob b : detail::reference_label(mask, conn)) {
    if (b.area < min_area) continue;
    b.label = static_cast<int>(out.size()) + 1;
    out.push_back(b);
  }
  return out;
}

constexpr double kPi = 3.14159265358979323846;

} // namespace

TEST_CASE("an empty mask has no blobs") {
  std::vector<std::uint8_t> pixels; // 0x0
  const Mask mask{pixels.data(), 0, 0};
  CHECK(label(mask).empty());
}

TEST_CASE("an all-background mask has no blobs") {
  std::vector<std::uint8_t> pixels(4 * 3, 0); // 4x3, all zero
  const Mask mask{pixels.data(), 4, 3};
  CHECK(label(mask, Connectivity::Four).empty());
  CHECK(label(mask, Connectivity::Eight).empty());
}

TEST_CASE("Mask::foreground reads the row-major buffer") {
  std::vector<std::uint8_t> pixels(4 * 3, 0);
  pixels[1 * 4 + 2] = 255; // (2, 1) lit
  const Mask mask{pixels.data(), 4, 3};
  CHECK(mask.foreground(2, 1));
  CHECK_FALSE(mask.foreground(0, 0));
  CHECK_FALSE(mask.foreground(3, 2));
}

TEST_CASE("a single filled rectangle is one blob, with the right stats") {
  const AsciiMask m = make({
      "......",
      ".###..",
      ".###..",
      "......",
  });
  const auto blobs = label(m.mask());
  REQUIRE(blobs.size() == 1);
  const Blob& b = blobs[0];
  CHECK(b.area == 6);
  CHECK(b.min_x == 1);
  CHECK(b.max_x == 3);
  CHECK(b.min_y == 1);
  CHECK(b.max_y == 2);
  CHECK(b.centroid_x == doctest::Approx(2.0));
  CHECK(b.centroid_y == doctest::Approx(1.5));
}

TEST_CASE("separate regions are separate blobs") {
  const AsciiMask m = make({
      "#..#",
      "#..#",
      "....",
      ".##.",
  });
  CHECK(label(m.mask(), Connectivity::Four).size() == 3); // left bar, right bar, bottom pair
}

TEST_CASE("a diagonal touch joins under 8-connectivity and splits under 4-connectivity") {
  const AsciiMask m = make({
      "#.",
      ".#",
  });
  CHECK(label(m.mask(), Connectivity::Eight).size() == 1);
  CHECK(label(m.mask(), Connectivity::Four).size() == 2);
}

TEST_CASE("a ring is a single blob — a hole does not split the foreground") {
  const AsciiMask m = make({
      "#####",
      "#...#",
      "#...#",
      "#####",
  });
  const auto blobs = label(m.mask());
  REQUIRE(blobs.size() == 1);
  const Blob& b = blobs[0];
  CHECK(b.area == 14); // 20 pixels minus a 3x2 hole
  CHECK(b.min_x == 0);
  CHECK(b.max_x == 4);
  CHECK(b.min_y == 0);
  CHECK(b.max_y == 3);
}

TEST_CASE("blobs are labelled 1-based in raster order of first encounter") {
  const AsciiMask m = make({
      "#.#",
      "...",
      "#..",
  });
  const auto blobs = label(m.mask(), Connectivity::Four);
  REQUIRE(blobs.size() == 3);
  CHECK(blobs[0].label == 1); // top-left
  CHECK(blobs[1].label == 2); // top-right
  CHECK(blobs[2].label == 3); // bottom-left
  CHECK(blobs[0].min_x == 0);
  CHECK(blobs[1].min_x == 2);
  CHECK(blobs[2].min_y == 2);
}

TEST_CASE("the union-find labeller matches the reference oracle") {
  const AsciiMask masks[] = {
      make({".###.", ".#.#.", ".###."}),                   // ring
      make({"#.#", "#.#", "###"}),                         // U: two labels merge at the bottom
      make({"#..#", "#..#", "....", ".##."}),              // separate regions
      make({"#.", ".#"}),                                  // diagonal touch
      make({"#####", "#...#", "#.#.#", "#...#", "#####"}), // frame + an isolated speck
      make({".##..##.", ".##..##.", "........", "..####..", "..####.."}),
  };
  for (const AsciiMask& m : masks) {
    for (const Connectivity conn : {Connectivity::Four, Connectivity::Eight}) {
      CAPTURE(m.width);
      CAPTURE(static_cast<int>(conn));
      CHECK(same_blobs(detail::union_find_label(m.mask(), conn),
                       detail::reference_label(m.mask(), conn)));
    }
  }
}

TEST_CASE("property: the fast path agrees with the oracle on random masks") {
  // Deterministic seed so any failure reproduces exactly.
  std::mt19937 rng(0xC0FFEEu);
  std::uniform_int_distribution<int> dim(0, 24); // include 0 (empty) up to 24x24
  std::uniform_real_distribution<double> density(0.0, 1.0);

  for (int iter = 0; iter < 800; ++iter) {
    const int w = dim(rng);
    const int h = dim(rng);
    std::bernoulli_distribution fg(density(rng)); // vary sparse..dense
    std::vector<std::uint8_t> pixels(static_cast<std::size_t>(w) * static_cast<std::size_t>(h));
    for (std::uint8_t& px : pixels) px = fg(rng) ? std::uint8_t{255} : std::uint8_t{0};
    const Mask mask{pixels.data(), w, h};

    for (const Connectivity conn : {Connectivity::Four, Connectivity::Eight}) {
      const bool ok = same_blobs(detail::union_find_label(mask, conn),
                                 detail::reference_label(mask, conn));
      if (!ok) {
        std::string art; // reproduce the exact mask on failure
        for (int y = 0; y < h; ++y) {
          for (int x = 0; x < w; ++x) art += mask.foreground(x, y) ? '#' : '.';
          art += '\n';
        }
        CAPTURE(iter);
        CAPTURE(w);
        CAPTURE(h);
        CAPTURE(static_cast<int>(conn));
        CAPTURE(art);
      }
      REQUIRE(ok);
    }
  }
}

// --- 0.2.0: shape (M5) ------------------------------------------------------------------------

TEST_CASE("shape: a one-pixel-wide line is fully elongated along its direction") {
  const auto horizontal = label(make({"......", ".####.", "......"}).mask());
  REQUIRE(horizontal.size() == 1);
  CHECK(horizontal[0].orientation == doctest::Approx(0.0));
  CHECK(horizontal[0].elongation == doctest::Approx(1.0));

  const auto vertical = label(make({".#.", ".#.", ".#.", ".#."}).mask());
  REQUIRE(vertical.size() == 1);
  CHECK(vertical[0].orientation == doctest::Approx(kPi / 2));
  CHECK(vertical[0].elongation == doctest::Approx(1.0));

  // y points down, so a line running down to the right has a positive angle
  const auto down_right = label(make({"#...", ".#..", "..#.", "...#"}).mask());
  REQUIRE(down_right.size() == 1);
  CHECK(down_right[0].orientation == doctest::Approx(kPi / 4));
  CHECK(down_right[0].elongation == doctest::Approx(1.0));

  const auto up_right = label(make({"...#", "..#.", ".#..", "#..."}).mask());
  REQUIRE(up_right.size() == 1);
  CHECK(up_right[0].orientation == doctest::Approx(-kPi / 4));
}

TEST_CASE("shape: a square or a single pixel has no preferred direction") {
  const auto square = label(make({"###", "###", "###"}).mask());
  REQUIRE(square.size() == 1);
  CHECK(square[0].orientation == 0.0);
  CHECK(square[0].elongation == doctest::Approx(0.0));

  const auto speck = label(make({"...", ".#.", "..."}).mask());
  REQUIRE(speck.size() == 1);
  CHECK(speck[0].orientation == 0.0);
  CHECK(speck[0].elongation == 0.0);
}

TEST_CASE("shape: a 6x2 bar is horizontal and partly elongated") {
  const auto bar = label(make({"######", "######"}).mask());
  REQUIRE(bar.size() == 1);
  // variances: x over 0..5 is 35/12, y over 0..1 is 1/4
  CHECK(bar[0].orientation == doctest::Approx(0.0));
  CHECK(bar[0].elongation == doctest::Approx(1.0 - std::sqrt(0.25 / (35.0 / 12.0))));
  CHECK(bar[0].elongation > 0.0);
  CHECK(bar[0].elongation < 1.0);
}

// --- 0.2.0: minimum area (M3) -------------------------------------------------------------------

TEST_CASE("min_area drops specks and renumbers the rest in raster order") {
  const AsciiMask m = make({
      "#....##",
      ".....##",
      "..#....",
      "###...#",
  });
  const auto all = label(m.mask(), Options{Connectivity::Four, 1});
  REQUIRE(all.size() == 4); // top-left speck, top-right square, bottom-left L, bottom-right speck
  const auto kept = label(m.mask(), Options{Connectivity::Four, 2});
  REQUIRE(kept.size() == 2);
  CHECK(kept[0].label == 1);
  CHECK(kept[0].min_x == 5); // the square, first in raster order once the speck before it is gone
  CHECK(kept[0].area == 4);
  CHECK(kept[1].label == 2);
  CHECK(kept[1].min_x == 0); // the L
  CHECK(kept[1].area == 4);
  for (std::size_t i = 0; i < kept.size(); ++i) CHECK(kept[i].label == static_cast<int>(i) + 1);
}

TEST_CASE("min_area of 0 or 1 keeps everything; one above the largest keeps nothing") {
  const AsciiMask m = make({"#.##", "..##"});
  CHECK(label(m.mask(), Options{Connectivity::Eight, 0}).size() == 2);
  CHECK(label(m.mask(), Options{Connectivity::Eight, 1}).size() == 2);
  CHECK(label(m.mask(), Options{Connectivity::Eight, 5}).empty());
}

// --- 0.2.0: a reusable Labeller (M4) ------------------------------------------------------------

TEST_CASE("a Labeller gives the same blobs as label() across frames of different sizes") {
  Labeller labeller;
  const AsciiMask big = make({"##..##", "##..##", "......", "..##.."});
  const AsciiMask small = make({"#.", ".#"});
  for (int round = 0; round < 3; ++round) {
    CHECK(same_blobs(labeller.label(big.mask()), label(big.mask())));
    CHECK(same_blobs(labeller.label(small.mask(), Options{Connectivity::Four, 1}),
                     label(small.mask(), Connectivity::Four)));
  }
  std::vector<std::uint8_t> none;
  CHECK(labeller.label(Mask{none.data(), 0, 0}).empty());
  CHECK(same_blobs(labeller.label(big.mask()), label(big.mask()))); // still fine after an empty frame
}

TEST_CASE("property: one reused Labeller, with random min_area, agrees with the filtered oracle") {
  // The same seeded masks as above, but through a single Labeller whose buffers are reused (and
  // shrink and grow) across every frame, with a random minimum area each time.
  std::mt19937 rng(0xC0FFEEu);
  std::uniform_int_distribution<int> dim(0, 24);
  std::uniform_real_distribution<double> density(0.0, 1.0);
  std::uniform_int_distribution<int> min_area_dist(0, 6);
  Labeller labeller;

  for (int iter = 0; iter < 800; ++iter) {
    const int w = dim(rng);
    const int h = dim(rng);
    std::bernoulli_distribution fg(density(rng));
    std::vector<std::uint8_t> pixels(static_cast<std::size_t>(w) * static_cast<std::size_t>(h));
    for (std::uint8_t& px : pixels) px = fg(rng) ? std::uint8_t{255} : std::uint8_t{0};
    const Mask mask{pixels.data(), w, h};
    const int min_area = min_area_dist(rng);

    for (const Connectivity conn : {Connectivity::Four, Connectivity::Eight}) {
      CAPTURE(iter);
      CAPTURE(min_area);
      CAPTURE(static_cast<int>(conn));
      REQUIRE(same_blobs(labeller.label(mask, Options{conn, min_area}),
                         reference_filtered(mask, conn, min_area)));
    }
  }
}
