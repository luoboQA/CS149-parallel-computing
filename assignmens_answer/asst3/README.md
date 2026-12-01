# Assignment 3: A Simple CUDA Renderer

The original handout is
[here](../../Programming_Assignments/asst3/README.md).

Below are the implementation notes and answers for the three CUDA programs:
SAXPY, scan/repeats, and the circle renderer.

## Part 1 — SAXPY

`saxpy/saxpy.cu` implements the host-side data movement around the provided
`saxpy_kernel`:

```cpp
cudaMalloc((void**)&device_x,      sizeof(float) * N);
cudaMalloc((void**)&device_y,      sizeof(float) * N);
cudaMalloc((void**)&device_result, sizeof(float) * N);

cudaMemcpy(device_x, xarray, sizeof(float) * N, cudaMemcpyHostToDevice);
cudaMemcpy(device_y, yarray, sizeof(float) * N, cudaMemcpyHostToDevice);

saxpy_kernel<<<blocks, threadsPerBlock>>>(
    N, alpha, device_x, device_y, device_result);

cudaMemcpy(resultarray, device_result, sizeof(float) * N,
           cudaMemcpyDeviceToHost);

cudaFree(device_x);
cudaFree(device_y);
cudaFree(device_result);
```

The kernel performs `result[i] = alpha * x[i] + y[i]` for every element. The
program reports the effective bandwidth, which is the relevant metric for this
memory-bound operation.

## Part 2 — Scan and finding repeats

### Work-efficient exclusive scan

`scan/scan.cu` implements the Blelloch upsweep/downsweep algorithm. The input
is first copied device-to-device into `result`, so the scan works in place on
the result buffer and leaves the caller's input untouched.

**Upsweep:** for `two_d = 1, 2, 4, ...`, each thread adds the pair
`(2*two_d*i + two_d - 1)` and `(2*two_d*i + 2*two_d - 1)`, storing the sum in
the right element. After `log2(N)` levels the last element holds the total.

**Root:** `setLastToZeroKernel` writes zero to the last element. This turns the
inclusive tree into the exclusive scan.

**Downsweep:** for `two_d = N/2, N/4, ..., 1`, each thread saves the left child,
writes the parent's value into the left child, and adds the saved left child to
the right child. After the last level every element is the exclusive prefix sum
of the original input.

Each level is one kernel launch with `N / (2 * two_d)` logical threads, rounded
up to whole blocks of `THREADS_PER_BLOCK` threads. The scan is work-efficient:
`O(N)` total operations over `O(log N)` launches.

### `find_repeats`

`find_repeats` returns every index `i` such that
`input[i] == input[i+1]`:

1. `repeatFlagsKernel` writes `flags[i] = (input[i] == input[i+1])` for
   `i < length - 1`, and zero for the tail of the power-of-two-sized buffer.
2. `exclusive_scan(flags, rounded_length, scan)` gives each repeat its output
   position.
3. `scatterRepeatsKernel` writes `i` to `output[scan[i]]` when `flags[i]` is
   set.
4. The number of repeats is `scan[length-1] + flags[length-1]`, read back to
   the host.

## Part 3 — Ordered, atomic-free circle renderer

`render/cudaRenderer.cu` uses a tiled, shared-memory renderer:

- Each block owns a `32 x 32` tile of the output image and a `32 x 8` thread
  block (256 threads).
- The tile's current pixels are loaded into shared memory as `float4`
  (`tile[32][32]`, 16 KB).
- Circles are processed in input-order chunks of `SCAN_BLOCK_DIM = 256`.
  For each chunk, every thread tests one circle against the tile's bounding
  box. A shared-memory exclusive scan compacts the circles that intersect the
  tile into `circleList`, preserving input order.
- Every thread owns a fixed set of pixels (its `(threadIdx.x, threadIdx.y)`
  positions). It blends every compacted circle into its own pixels in order,
  then the block synchronizes before the next chunk.

Because a pixel is written by exactly one thread, and that thread applies the
circles in input order, the renderer is correct without atomics or a global
sort. The shared-memory tile also removes global-memory traffic for the
intermediate image. This satisfies the assignment's ordering requirement
(images must match the reference renderer exactly) while exposing parallelism
across tiles and across pixels within a tile.

## Building and running

```sh
cd saxpy  && make && ./cudaSaxpy
cd ../scan && make && ./cudaScan
cd ../render && make && ./render
```

A CUDA-capable GPU and the CUDA toolkit are required. The code was written
against the starter Makefiles and uses only standard CUDA runtime APIs
(`cudaMalloc`, `cudaMemcpy`, `cudaFree`, kernel launches,
`cudaDeviceSynchronize`).
