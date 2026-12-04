# Changelog

All notable changes to this project are documented here.
Format: [Keep a Changelog](https://keepachangelog.com/en/1.1.0/); versioning: [SemVer](https://semver.org/).

## [Unreleased]

### Documentation
- README performance table re-measured for 0.2.0 on the same Apple Silicon Mac: 0.94 ms per 640×480
  frame (0.87 ms in 0.1.0), level with a good flood fill now that both compute blob shape, 28× the
  naive labeller. Added a CMake-free benchmark command.
- WebAssembly module size corrected to ~20 KB (it grew from ~16 KB in 0.2.0).
- The npm README and `index.mjs` overstated reuse in the browser: the WebAssembly memory is reused
  frame to frame, but the returned blob objects are new each frame. Reworded.

## [0.2.0] - 2026-12-03

### Added
- Minimum-area filter: `motes::Options { connectivity, min_area }` and `label(mask, options)`; in
  JavaScript, `{ minArea }` on `label` and `labelImageData`. Smaller blobs are dropped and the rest
  renumbered 1..n in raster order, so `blobs[i].label == i + 1` still holds.
- `motes::Labeller`, a reusable labeller that keeps its scratch buffers between calls: frame after
  frame of the same size allocates nothing once warmed up. The WebAssembly module now labels with one
  long-lived `Labeller`, and the JS wrapper reuses its heap buffer for the mask instead of allocating
  and freeing one per call. Natively this matches a fresh `label()` for speed (the benchmark now
  times both); the gain is no per-frame allocation.
- Blob shape from second moments: `orientation` (major axis angle in radians, in (-π/2, π/2], from +x
  towards +y) and `elongation` (0 with no preferred direction, approaching 1 as the blob stretches,
  exactly 1 for a one-pixel line), in C++ and JavaScript. Both labellers compute them from exact
  integer sums, so the property test still compares the fast path with the reference field by field.
- Tests: shape cases, the area filter, and a second property test that runs 800 random masks through
  one reused `Labeller` with a random minimum area against the filtered reference.

### Changed
- Accumulating the moments costs about 10% in the native benchmark. The free `label()` is now a thin
  wrapper over a temporary `Labeller`; results are unchanged apart from the new fields.

## [0.1.1] - 2026-09-25

### Fixed
- Build the WebAssembly module with `-sDYNAMIC_EXECUTION=0` so embind no longer generates its call
  invokers with `new Function(...)`. Under a strict Content-Security-Policy (no `'unsafe-eval'`) the
  previous build threw `EvalError` from `createJsInvoker` on first use; the module now runs with only
  the narrow `'wasm-unsafe-eval'` allowed. No API change; the `.wasm` and all smoke checks are
  unchanged, and the JS glue shrinks from ~30 KB to ~28 KB.

## [0.1.0] - 2026-09-25

### Added
- Project scaffold: header-only CMake library (`motes::motes`), public API — `Mask`, `Blob`,
  `Connectivity`, and a stub `label()` — a doctest harness, GitHub Actions CI (Linux + macOS),
  README, MIT licence.
- Reference labeller: `label()` now finds real blobs via an iterative flood fill
  (`detail::reference_label`) — the correctness oracle for the fast path to come. Full blob stats
  (bounding box, pixel area, area-weighted centroid), 4- and 8-connectivity. Tests cover a single
  blob's stats, separate regions, the diagonal 4-vs-8 split, a ring/hole, and raster-order labels.
- Fast path: `label()` now uses a two-pass **union-find** connected-components labeller
  (`detail::union_find_label`, with a path-halving / union-by-size disjoint-set); the flood-fill
  reference is retained as the oracle. Both emit the same blobs, in the same raster order, with full
  stats. Parity tests confirm agreement on fixed masks, including a U-shape that merges labels.
- Property test: 800 random masks (varied size and density, fixed seed) assert the fast path equals
  the oracle for both connectivities — ~1600 comparisons — printing the offending mask if they ever
  differ. The labeller's correctness is pinned, not just spot-checked.
- Benchmark: a self-contained `std::chrono` harness (`bench/bench.cpp`, built at `-O3`, not run by
  ctest) with a naive iterative baseline. On an Apple Silicon Mac a 640×480 frame labels in ~0.87 ms
  (353 MPix/s, ~1150 fps) — ~1.1× a good flood fill (linear either way) and ~31× the naive iterative
  approach. Full table in the README.
- WebAssembly: an Emscripten/embind binding (`web/binding.cpp`) exposing `labelMask` to JavaScript,
  a `web/build.sh` producing a ~16 KB `.wasm` plus an ES-module loader, and a Node smoke test
  (`web/smoke.mjs`) confirming the WASM path returns the same blobs as native. CI builds and
  smoke-tests it (setup-emsdk).
- npm package: an ergonomic wrapper (`web/index.mjs`) — `label(mask, w, h, opts)` and
  `labelImageData(image, opts)` (threshold an RGBA image, then label), hiding the malloc/free — with
  TypeScript types (`index.d.ts`) and package metadata (`@raby/motes@0.1.0`, `files`, `exports`, a
  `prepublishOnly` that builds + smoke-tests). The published tarball is ~20 KB (7 files). The smoke
  test now exercises the public API including `labelImageData` and undersized-mask error handling.
