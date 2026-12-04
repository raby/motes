// Emscripten/embind binding for motes: expose `labelMask` to JavaScript.
//
// The JS side copies the mask into a WASM-heap buffer it reuses between calls and passes its
// pointer; this wraps it in a motes::Mask (no copy), labels it with one long-lived motes::Labeller
// (whose scratch buffers are reused frame after frame), and returns a JS array of plain blob objects.
// Kept tiny on purpose: the ergonomic wrapper (buffer management, ImageData -> mask) lives in JS.
#include <emscripten/bind.h>
#include <emscripten/val.h>

#include <cstdint>

#include "motes/motes.hpp"

namespace {

motes::Labeller& labeller() {
  static motes::Labeller instance; // one per module; JS calls are single-threaded
  return instance;
}

emscripten::val label_mask(std::uintptr_t data_ptr, int width, int height, int connectivity,
                           int min_area) {
  const auto* data = reinterpret_cast<const std::uint8_t*>(data_ptr);
  const motes::Mask mask{data, width, height};
  motes::Options options;
  options.connectivity = (connectivity == 4) ? motes::Connectivity::Four : motes::Connectivity::Eight;
  options.min_area = min_area;

  emscripten::val out = emscripten::val::array();
  for (const motes::Blob& b : labeller().label(mask, options)) {
    emscripten::val o = emscripten::val::object();
    o.set("label", b.label);
    o.set("minX", b.min_x);
    o.set("minY", b.min_y);
    o.set("maxX", b.max_x);
    o.set("maxY", b.max_y);
    o.set("area", b.area);
    o.set("centroidX", b.centroid_x);
    o.set("centroidY", b.centroid_y);
    o.set("orientation", b.orientation);
    o.set("elongation", b.elongation);
    out.call<void>("push", o);
  }
  return out;
}

} // namespace

EMSCRIPTEN_BINDINGS(motes_module) {
  emscripten::function("labelMask", &label_mask);
}
