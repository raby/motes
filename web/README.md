# motes

Small, fast, dependency-free **connected-components / blob detection**, compiled to **WebAssembly**.
Give it a binary mask (or an image + a threshold); get back the connected regions, each with a
bounding box, area, centroid, orientation and elongation. The core is a header-only C++ library — this is its web build.

```sh
npm install @raby/motes
```

## Usage

```js
import { labelImageData, label } from '@raby/motes'

// From a canvas ImageData (thresholded on luma, default 128):
const image = ctx.getImageData(0, 0, canvas.width, canvas.height)
const blobs = await labelImageData(image, { threshold: 128, connectivity: 8 })

for (const b of blobs) {
  // b.label, b.minX, b.minY, b.maxX, b.maxY, b.area, b.centroidX, b.centroidY, b.orientation, b.elongation
  ctx.strokeRect(b.minX, b.minY, b.maxX - b.minX + 1, b.maxY - b.minY + 1)
}

// Or from a raw binary mask (width*height bytes; any non-zero byte is foreground):
const mask = new Uint8Array(width * height)
const blobs2 = await label(mask, width, height, { connectivity: 4, minArea: 20 })
```

Both functions are `async` (the WASM module loads once, lazily, then is cached). Call them every
frame of a video: the mask buffer in the WebAssembly heap and the labeller's scratch memory are
reused, so same-sized frames need no new WebAssembly memory after the first (the returned blob
objects are still new each frame). Everything runs **in the browser** — no server, no upload.

## API

- `label(mask: Uint8Array, width, height, { connectivity?: 4 | 8, minArea? }): Promise<Blob[]>`
- `labelImageData(image: { data, width, height }, { threshold?: 0..255, connectivity?: 4 | 8, minArea? }): Promise<Blob[]>`
- `Blob = { label, minX, minY, maxX, maxY, area, centroidX, centroidY, orientation, elongation }` —
  the label is 1-based, in raster order; the bounding box is inclusive; the centroid is
  area-weighted. `minArea` (default 1) drops smaller blobs and renumbers the rest 1..n.
  `orientation` is the major axis angle in radians, in (-π/2, π/2], from +x towards +y (y down);
  `elongation` runs from 0 (no preferred direction) towards 1 (exactly 1 for a one-pixel line).

## Performance

Real-time by design: a 640×480 frame labels in well under a millisecond (see the
[C++ benchmark](https://github.com/raby/motes#performance)). The WASM is ~20 KB.

## Licence

[MIT](LICENSE) © Raby Whyte
