// motes — small, fast, dependency-free connected-components / blob detection for C++.
//
// Header-only, C++17, zero dependencies. Give it a binary mask; get back the connected regions
// ("motes"), each with a bounding box, pixel area, centroid, orientation and elongation. The public
// entry points are `motes::label` and, for video loops, a reusable `motes::Labeller`; both run a
// two-pass union-find labeller. A flood fill (`detail::reference_label`) is kept as the reference
// the fast path is tested against.
#ifndef MOTES_MOTES_HPP
#define MOTES_MOTES_HPP

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

namespace motes {

// Pixel connectivity used when deciding whether two foreground pixels belong to the same blob.
enum class Connectivity { Four = 4, Eight = 8 };

// A read-only view over a binary mask: row-major, `width * height` bytes, any non-zero byte is
// foreground. `motes` never owns, copies or frees the pixels — the caller keeps them alive.
struct Mask {
  const std::uint8_t* data = nullptr;
  int width = 0;
  int height = 0;

  // Is the pixel at (x, y) foreground? No bounds check — callers stay within [0,width)×[0,height).
  bool foreground(int x, int y) const {
    return data[static_cast<std::size_t>(y) * static_cast<std::size_t>(width) +
                static_cast<std::size_t>(x)] != 0;
  }
};

// One connected region ("mote"): a label (1-based, in raster order of first encounter), an
// inclusive bounding box, the pixel area, the area-weighted centroid, and its shape from second
// moments.
struct Blob {
  int label = 0;
  int min_x = 0;
  int min_y = 0;
  int max_x = 0;
  int max_y = 0;
  int area = 0;
  double centroid_x = 0.0;
  double centroid_y = 0.0;
  // Angle of the major axis, in radians in (-pi/2, pi/2], measured from +x towards +y (image
  // coordinates, so y points down: a positive angle tilts the axis down to the right). 0 when the
  // blob has no preferred direction (a single pixel, a square, a disc).
  double orientation = 0.0;
  // How stretched the blob is: 1 - sqrt(minor / major) of the second-moment eigenvalues. 0 for a
  // blob with no preferred direction, approaching 1 as it stretches, exactly 1 for a one-pixel-wide
  // line.
  double elongation = 0.0;
};

// How to label. `min_area` drops blobs with fewer pixels than this (specks); the blobs that remain
// are renumbered so labels stay 1..n in raster order and `blobs[i].label == i + 1`.
struct Options {
  Connectivity connectivity = Connectivity::Eight;
  int min_area = 1;
};

namespace detail {

// Running sums of a blob's pixel coordinates and their products. Every term is an integer, so the
// sums are exact (well below 2^53 for any realistic image) whatever order the pixels arrive in,
// which keeps the two labellers' results bit-for-bit comparable.
struct Moments {
  double sx = 0.0;
  double sy = 0.0;
  double sxx = 0.0;
  double syy = 0.0;
  double sxy = 0.0;
  void add(int x, int y) {
    const double dx = x;
    const double dy = y;
    sx += dx;
    sy += dy;
    sxx += dx * dx;
    syy += dy * dy;
    sxy += dx * dy;
  }
};

// Fill in a blob's centroid, orientation and elongation from its moments (`b.area` must be set).
inline void finish(Blob& b, const Moments& m) {
  constexpr double kPi = 3.14159265358979323846;
  const double n = static_cast<double>(b.area);
  b.centroid_x = m.sx / n;
  b.centroid_y = m.sy / n;
  // Central second moments (variances and covariance), from the exact sums.
  const double mu20 = (m.sxx - m.sx * m.sx / n) / n;
  const double mu02 = (m.syy - m.sy * m.sy / n) / n;
  const double mu11 = (m.sxy - m.sx * m.sy / n) / n;
  const double half_diff = (mu20 - mu02) / 2.0;
  const double mean = (mu20 + mu02) / 2.0;
  const double spread = std::sqrt(half_diff * half_diff + mu11 * mu11);
  const double major = mean + spread;
  const double minor = std::max(0.0, mean - spread);
  if (spread <= 1e-12 * std::max(1.0, mean)) {
    b.orientation = 0.0; // no preferred direction
  } else {
    double theta = 0.5 * std::atan2(2.0 * mu11, mu20 - mu02);
    if (theta <= -kPi / 2.0) theta += kPi; // keep the range (-pi/2, pi/2]
    b.orientation = theta;
  }
  b.elongation = (major > 0.0) ? 1.0 - std::sqrt(minor / major) : 0.0;
}

// Reference labeller: an iterative flood fill, one region at a time. Simple and obviously
// correct — the oracle for testing the fast path, and the current implementation of `label`.
// Assumes `mask.width * mask.height` fits in an int (true for any realistic image).
inline std::vector<Blob> reference_label(const Mask& mask, Connectivity conn) {
  std::vector<Blob> blobs;
  if (mask.data == nullptr || mask.width <= 0 || mask.height <= 0) return blobs;

  const int w = mask.width;
  const int h = mask.height;
  // Neighbour offsets: [0,4) are the orthogonal (4-connected) directions, [4,8) the diagonals.
  static constexpr int dx8[] = {1, -1, 0, 0, 1, 1, -1, -1};
  static constexpr int dy8[] = {0, 0, 1, -1, 1, -1, 1, -1};
  const int ndir = (conn == Connectivity::Eight) ? 8 : 4;

  std::vector<int> labels(static_cast<std::size_t>(w) * static_cast<std::size_t>(h), 0);
  std::vector<int> stack; // pixel indices (y*w + x)
  int next_label = 0;

  for (int sy = 0; sy < h; ++sy) {
    for (int sx = 0; sx < w; ++sx) {
      const std::size_t seed =
          static_cast<std::size_t>(sy) * static_cast<std::size_t>(w) + static_cast<std::size_t>(sx);
      if (!mask.foreground(sx, sy) || labels[seed] != 0) continue;

      ++next_label;
      Blob b;
      b.label = next_label;
      b.min_x = b.max_x = sx;
      b.min_y = b.max_y = sy;
      Moments moments;
      int area = 0;

      labels[seed] = next_label;
      stack.clear();
      stack.push_back(static_cast<int>(seed));

      while (!stack.empty()) {
        const int p = stack.back();
        stack.pop_back();
        const int px = p % w;
        const int py = p / w;

        ++area;
        moments.add(px, py);
        if (px < b.min_x) b.min_x = px;
        if (px > b.max_x) b.max_x = px;
        if (py < b.min_y) b.min_y = py;
        if (py > b.max_y) b.max_y = py;

        for (int d = 0; d < ndir; ++d) {
          const int nx = px + dx8[d];
          const int ny = py + dy8[d];
          if (nx < 0 || nx >= w || ny < 0 || ny >= h) continue;
          const std::size_t n =
              static_cast<std::size_t>(ny) * static_cast<std::size_t>(w) + static_cast<std::size_t>(nx);
          if (labels[n] != 0 || !mask.foreground(nx, ny)) continue;
          labels[n] = next_label;
          stack.push_back(static_cast<int>(n));
        }
      }

      b.area = area;
      finish(b, moments);
      blobs.push_back(b);
    }
  }
  return blobs;
}

// Disjoint-set (union-find) over provisional labels, with path halving and union by size.
class UnionFind {
 public:
  // Add a new singleton set; returns its id.
  int make() {
    parent_.push_back(static_cast<int>(parent_.size()));
    size_.push_back(1);
    return static_cast<int>(parent_.size()) - 1;
  }
  int count() const { return static_cast<int>(parent_.size()); }
  // Empty the structure, keeping its memory for the next use.
  void clear() {
    parent_.clear();
    size_.clear();
  }
  int find(int x) {
    while (parent_[static_cast<std::size_t>(x)] != x) {
      parent_[static_cast<std::size_t>(x)] =
          parent_[static_cast<std::size_t>(parent_[static_cast<std::size_t>(x)])]; // path halving
      x = parent_[static_cast<std::size_t>(x)];
    }
    return x;
  }
  void unite(int a, int b) {
    a = find(a);
    b = find(b);
    if (a == b) return;
    if (size_[static_cast<std::size_t>(a)] < size_[static_cast<std::size_t>(b)]) std::swap(a, b);
    parent_[static_cast<std::size_t>(b)] = a;
    size_[static_cast<std::size_t>(a)] += size_[static_cast<std::size_t>(b)];
  }

 private:
  std::vector<int> parent_;
  std::vector<int> size_;
};

// Drop blobs smaller than `min_area` and renumber the rest 1..n, keeping raster order.
inline void drop_small(std::vector<Blob>& blobs, int min_area) {
  if (min_area <= 1) return;
  std::size_t kept = 0;
  for (const Blob& b : blobs) {
    if (b.area < min_area) continue;
    blobs[kept] = b;
    blobs[kept].label = static_cast<int>(kept) + 1;
    ++kept;
  }
  blobs.resize(kept);
}

} // namespace detail

// A reusable labeller. It keeps its scratch buffers (one int per pixel, plus the union-find and
// per-blob accumulators) between calls, so labelling frame after frame of the same size allocates
// nothing once warmed up. Not thread-safe: use one per thread.
//
//   motes::Labeller labeller;
//   for (;;) {
//     const auto& blobs = labeller.label(next_frame(), {motes::Connectivity::Eight, 20});
//     ...
//   }
class Labeller {
 public:
  // Label the foreground of `mask`. The returned blobs belong to the labeller and stay valid until
  // its next call; copy them to keep them. Same results as `motes::label`.
  const std::vector<Blob>& label(const Mask& mask, const Options& options = {}) {
    blobs_.clear();
    if (mask.data == nullptr || mask.width <= 0 || mask.height <= 0) return blobs_;
    label_into(mask, options.connectivity);
    detail::drop_small(blobs_, options.min_area);
    return blobs_;
  }

 private:
  // Classic two-pass connected-components labelling. Pass one assigns provisional labels and
  // unions equivalences from already-visited neighbours; pass two resolves each pixel to its set's
  // root, maps roots to final 1-based labels in raster order, and accumulates blob stats. Produces
  // the same blobs as `detail::reference_label`. Assumes width*height fits in an int.
  void label_into(const Mask& mask, Connectivity conn) {
    const int w = mask.width;
    const int h = mask.height;
    const bool eight = (conn == Connectivity::Eight);
    const auto at = [w](int x, int y) {
      return static_cast<std::size_t>(y) * static_cast<std::size_t>(w) + static_cast<std::size_t>(x);
    };

    uf_.clear();
    uf_.make(); // id 0 is the "no label" sentinel; provisional labels start at 1
    prov_.assign(static_cast<std::size_t>(w) * static_cast<std::size_t>(h), 0);

    // Pass one: provisional labels + equivalences from prior neighbours (W, N, and NW, NE for 8-conn).
    for (int y = 0; y < h; ++y) {
      for (int x = 0; x < w; ++x) {
        if (!mask.foreground(x, y)) continue;
        int best = 0;
        const auto consider = [&](int nx, int ny) {
          if (nx < 0 || nx >= w || ny < 0 || ny >= h) return;
          const int lab = prov_[at(nx, ny)];
          if (lab == 0) return;
          if (best == 0) {
            best = lab;
          } else {
            uf_.unite(best, lab);
            best = uf_.find(best);
          }
        };
        consider(x - 1, y); // W
        consider(x, y - 1); // N
        if (eight) {
          consider(x - 1, y - 1); // NW
          consider(x + 1, y - 1); // NE
        }
        if (best == 0) best = uf_.make();
        prov_[at(x, y)] = best;
      }
    }

    // Pass two: resolve roots -> final 1-based labels (raster order), accumulate stats.
    final_of_root_.assign(static_cast<std::size_t>(uf_.count()), 0);
    moments_.clear();
    int next_final = 0;
    for (int y = 0; y < h; ++y) {
      for (int x = 0; x < w; ++x) {
        const int pl = prov_[at(x, y)];
        if (pl == 0) continue;
        const int root = uf_.find(pl);
        int fl = final_of_root_[static_cast<std::size_t>(root)];
        if (fl == 0) {
          fl = ++next_final;
          final_of_root_[static_cast<std::size_t>(root)] = fl;
          Blob nb;
          nb.label = fl;
          nb.min_x = nb.max_x = x;
          nb.min_y = nb.max_y = y;
          blobs_.push_back(nb);
          moments_.emplace_back();
        }
        Blob& b = blobs_[static_cast<std::size_t>(fl) - 1];
        ++b.area;
        moments_[static_cast<std::size_t>(fl) - 1].add(x, y);
        if (x < b.min_x) b.min_x = x;
        if (x > b.max_x) b.max_x = x;
        if (y < b.min_y) b.min_y = y;
        if (y > b.max_y) b.max_y = y;
      }
    }
    for (std::size_t i = 0; i < blobs_.size(); ++i) detail::finish(blobs_[i], moments_[i]);
  }

  std::vector<int> prov_;
  detail::UnionFind uf_;
  std::vector<int> final_of_root_;
  std::vector<detail::Moments> moments_;
  std::vector<Blob> blobs_;
};

namespace detail {

// The fast path as a plain function, for tests and one-off use: a fresh `Labeller`, no filtering.
inline std::vector<Blob> union_find_label(const Mask& mask, Connectivity conn) {
  Labeller labeller;
  return labeller.label(mask, Options{conn, 1});
}

} // namespace detail

// Label the foreground of `mask` into connected blobs, one `Blob` per region.
inline std::vector<Blob> label(const Mask& mask, Connectivity conn = Connectivity::Eight) {
  return detail::union_find_label(mask, conn);
}

// Label with options: connectivity, and a minimum area below which blobs are dropped.
inline std::vector<Blob> label(const Mask& mask, const Options& options) {
  Labeller labeller;
  return labeller.label(mask, options);
}

} // namespace motes

#endif // MOTES_MOTES_HPP
