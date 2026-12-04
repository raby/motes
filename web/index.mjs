// motes — connected-components / blob detection in the browser (and Node), via WebAssembly.
//
// Public API:
//   label(mask, width, height, options?)  — label a raw binary mask
//   labelImageData(image, options?)       — threshold an RGBA image, then label it
//
// The WASM module loads once, lazily, and is cached. Both functions are async. For video, call them
// frame after frame: the mask buffer in the WASM heap and the labeller's scratch memory are reused,
// so a steady stream of same-sized frames needs no new WASM memory after the first (the returned
// blob objects are still created per frame).
import createMotes from './motes.mjs'

let modulePromise = null
function moduleReady() {
  if (modulePromise === null) modulePromise = createMotes()
  return modulePromise
}

// A WASM-heap buffer for the mask, kept between calls and grown when a frame is larger.
let heapMask = { ptr: 0, size: 0 }
function maskBuffer(Module, n) {
  if (heapMask.size < n) {
    if (heapMask.ptr !== 0) Module._free(heapMask.ptr)
    heapMask = { ptr: 0, size: 0 } // stays consistent if the allocation below throws
    heapMask = { ptr: Module._malloc(n), size: n }
  }
  return heapMask.ptr
}

/**
 * Label the foreground of a binary mask into connected blobs.
 *
 * @param {Uint8Array} mask  width*height bytes, row-major; any non-zero byte is foreground.
 * @param {number} width
 * @param {number} height
 * @param {{connectivity?: 4|8, minArea?: number}} [options]  pixel connectivity (default 8);
 *   minArea drops blobs with fewer pixels (default 1, keep everything) and renumbers the rest.
 * @returns {Promise<Array<{label:number,minX:number,minY:number,maxX:number,maxY:number,area:number,centroidX:number,centroidY:number,orientation:number,elongation:number}>>}
 */
export async function label(mask, width, height, options = {}) {
  const connectivity = options.connectivity === 4 ? 4 : 8
  const minArea = options.minArea ?? 1
  if (!Number.isInteger(minArea) || minArea < 0) {
    throw new RangeError(`motes.label: minArea must be a non-negative integer, got ${minArea}`)
  }
  if (!Number.isInteger(width) || !Number.isInteger(height) || width < 0 || height < 0) {
    throw new RangeError(`motes.label: width and height must be non-negative integers, got ${width} x ${height}`)
  }
  const n = width * height
  if (n === 0) return []
  if (!mask || typeof mask.length !== 'number' || mask.length < n) {
    throw new RangeError(
      `motes.label: mask needs at least ${n} bytes for ${width}x${height}, got ${mask ? mask.length : 'nothing'}`,
    )
  }

  const Module = await moduleReady()
  const ptr = maskBuffer(Module, n)
  // Read HEAPU8 after allocating: growing the heap replaces the view.
  Module.HEAPU8.set(mask.subarray(0, n), ptr)
  return Module.labelMask(ptr, width, height, connectivity, Math.min(minArea, 2147483647))
}

/**
 * Threshold an RGBA image to a binary mask (luma >= threshold is foreground), then label it.
 *
 * @param {{data: Uint8Array|Uint8ClampedArray, width: number, height: number}} image  e.g. a canvas ImageData.
 * @param {{threshold?: number, connectivity?: 4|8, minArea?: number}} [options]  luma threshold 0..255 (default 128).
 * @returns {Promise<Array>}  same blob shape as `label`.
 */
export async function labelImageData(image, options = {}) {
  const { data, width, height } = image
  if (!Number.isInteger(width) || !Number.isInteger(height) || width < 0 || height < 0) {
    throw new RangeError(`motes.labelImageData: width and height must be non-negative integers, got ${width} x ${height}`)
  }
  if (!data || data.length < width * height * 4) {
    throw new RangeError(
      `motes.labelImageData: RGBA data needs ${width * height * 4} bytes for ${width}x${height}, got ${data ? data.length : 'nothing'}`,
    )
  }
  const threshold = options.threshold ?? 128
  const mask = new Uint8Array(width * height)
  for (let i = 0, p = 0; i < mask.length; i++, p += 4) {
    const luma = 0.299 * data[p] + 0.587 * data[p + 1] + 0.114 * data[p + 2]
    mask[i] = luma >= threshold ? 255 : 0
  }
  return label(mask, width, height, options)
}
