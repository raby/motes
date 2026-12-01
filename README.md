# motes

[![CI](https://github.com/raby/motes/actions/workflows/ci.yml/badge.svg)](https://github.com/raby/motes/actions/workflows/ci.yml) [![npm](https://img.shields.io/npm/v/@raby/motes)](https://www.npmjs.com/package/@raby/motes)

> Small, fast, dependency-free **connected-components / blob detection** for C++ — and the browser,
> via WebAssembly.

`motes` finds the connected regions ("motes") in a binary mask and returns each as a blob with a
bounding box, pixel area and centroid. No OpenCV, no dependencies — one header for C++, and an npm
package ([`@raby/motes`](https://www.npmjs.com/package/@raby/motes)) for the web.

> **Status: 0.1.1 on npm.** The union-find labeller, blob stats, a brute-force property test, a
> benchmark and the WebAssembly build are in, and a live webcam demo runs at
> [digitalbluebird.com/work/motes](https://digitalbluebird.com/work/motes). See [Roadmap](#roadmap).

## 30-second example

```cpp
#include <motes/motes.hpp>

// `mask` is width*height bytes, row-major; any non-zero byte is foreground.
motes::Mask mask{pixels.data(), width, height};

std::vector<motes::Blob> blobs = motes::label(mask, motes::Connectivity::Eight);
for (const motes::Blob& b : blobs) {
    // b.label, b.min_x..b.max_y, b.area, b.centroid_x, b.centroid_y
}
```

## Why

Detecting the blobs in a thresholded image is a small, classic computer-vision job — object
counting, particle analysis, OCR pre-processing, motion blobs from a camera. The usual answer is to
pull in all of OpenCV. `motes` is the small alternative: a single header, provably correct, fast, and
portable enough to run in a browser tab.

## Design

- **Header-only C++17**, zero dependencies.
- Two-pass **union-find** connected-components labelling, 4- or 8-connectivity.
- **Stateless and thread-safe** — `label` reads the mask and returns a fresh result, holding no
  shared state, so it is safe to call concurrently.
- Correctness pinned by a **property test** against a brute-force reference.
- A self-contained **benchmark** (`bench/`) with published numbers (below).
- Compiles to **WebAssembly** (Emscripten) and ships on **npm** for the web.

## Build & test

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure
```

Header-only, so to *use* it you only need the `include/` directory (or add this repo via CMake
`FetchContent` and link `motes::motes`).

## Performance

Connected-components labelling is inherently linear, so `motes` is only *modestly* faster than a
good flood fill — the honest wins are that it is **real-time** and far quicker than the naive way.

Measured on an Apple Silicon Mac (clang `-O3`, best of many reps; numbers are machine-dependent),
on synthetic frames of random filled rectangles:

| Resolution | motes | throughput | vs flood fill | vs naive iterative |
|---|---|---|---|---|
| 640×480 | 0.87 ms | 353 MPix/s (~1150 fps) | 1.06× | **31× faster** |
| 1280×720 | 3.9 ms | 238 MPix/s (~258 fps) | 1.11× | — |
| 1920×1080 | 11.2 ms | 186 MPix/s (~90 fps) | 1.13× | — |

A webcam frame is labelled in well under a millisecond — roughly 38× the headroom needed for 30fps —
which is what makes the live browser demo possible. Run it yourself:

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release && cmake --build build
./build/motes_bench
```

## In the browser (npm)

The same core ships to npm as a ~16 KB WebAssembly module (`@raby/motes`) — see [`web/`](web/):

```js
import { labelImageData } from '@raby/motes'

const image = ctx.getImageData(0, 0, canvas.width, canvas.height)
const blobs = await labelImageData(image, { threshold: 128, connectivity: 8 })
// each blob: { label, minX, minY, maxX, maxY, area, centroidX, centroidY }
```

Everything runs client-side — no server, no upload.

## Roadmap

Built in small, reviewed slices: C++ core (labeller → blob stats → property test → benchmark) →
WebAssembly + npm → a live webcam demo, written up as a
[case study](https://digitalbluebird.com/work/motes). Next, roughly in order:

- a minimum-area filter, to drop specks before they reach your code (core and WebAssembly);
- a `label` overload that reuses caller-owned buffers, for video loops without per-frame allocation;
- per-blob orientation and elongation, from second moments.

## Releasing

Pushing a version tag publishes to npm from CI ([`release.yml`](.github/workflows/release.yml)): it
checks the tag matches `web/package.json`'s version and that `CHANGELOG.md` has an entry for it, runs the
`prepublishOnly` checks, publishes with provenance, and creates a GitHub Release from the CHANGELOG
entry. npm trusts the workflow directly (trusted publishing), so no npm token is stored: the one-time
setup is on npmjs.com, under `@raby/motes` → Settings → Trusted publisher → GitHub Actions (user `raby`,
repository `motes`, workflow `release.yml`).

Each release: bump the version in `web/package.json`, move `CHANGELOG.md`'s **Unreleased** entries into a
dated section, commit, then `git tag vX.Y.Z && git push origin vX.Y.Z`.

## Licence

[MIT](LICENSE) © Raby Whyte
