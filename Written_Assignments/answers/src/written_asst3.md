# Written Assignment 3 — Improving Locality on Specialized Hardware

Answers to the graded problems (Problems 1–5). The practice problems are not
included.

Throughout, a float is 4 bytes.

---

## Problem 1 — Image blur

### (A) Arithmetic intensity of the two-pass blur

Each output pixel of a 3-tap 1D blur performs three multiply-adds. Counting a
multiply and an add separately, that is 6 FP ops per pixel.

- Horizontal pass: \(W(H+2)\) pixels × 6 ops.
- Vertical pass: \(WH\) pixels × 6 ops.
- Total: approximately \(12WH\) FP ops.

Memory traffic (cache hits do not count):

- Read `input` once: \((W+2)(H+2) \approx WH\) elements.
- Write `tmp_buf`: \(W(H+2) \approx WH\) elements.
- Read `tmp_buf`: \(WH\) elements (the cache retains the few rows needed by
  the vertical pass, so each element is fetched once).
- Write `output`: \(WH\) elements.

Total: \(4WH\) elements \(=16WH\) bytes.

\[
\text{AI} = \frac{12WH}{16WH} = \frac{3}{4}
= 0.75\ \text{FP ops/byte}
\]

**Answer: 0.75 ops/byte.**

### (B) Peak performance on the 1 TB/s, 1 TFLOPS machine

At 0.75 ops/byte and 1 TB/s, the bandwidth can supply

\[
0.75 \times 10^{12} = 0.75\ \text{TFLOPS}
\]

which is below the 1 TFLOPS arithmetic peak. The program is bandwidth-bound.

**Answer: 0.75 TFLOPS.**

### (C) Line-buffer implementation

The vertical pass needs a 3-row window (`j`, `j+1`, `j+2`). To let the producer
and consumer both make forward progress concurrently, the buffer needs one
extra row: the 3 rows currently being consumed plus the next row being
produced. With only 3 rows the producer stalls while the consumer works and
vice versa; 4 rows remove that stall.

```c
int WIDTH  = 1024;
int HEIGHT = 1024;
float input[(WIDTH+2) * (HEIGHT+2)];
float output[WIDTH * HEIGHT];
float weights[] = {1.0/3, 1.0/3, 1.0/3};

LINEBUFF<float> line_buf[4][WIDTH];   // 4 rows, WIDTH columns

// ---------------- Thread 1: horizontal blur (producer) ----------------
line_buf.reset();
for (int j = 0; j < HEIGHT + 2; j++) {
    for (int i = 0; i < WIDTH; i++) {
        float tmp = 0.f;
        for (int ii = 0; ii < 3; ii++)
            tmp += input[j*(WIDTH+2) + i + ii] * weights[ii];
        line_buf.enq(tmp);            // stalls if the buffer is full
    }
}

// ---------------- Thread 2: vertical blur (consumer) -----------------
for (int j = 0; j < HEIGHT; j++) {
    line_buf.waitforrows(3);          // need rows j, j+1, j+2
    for (int i = 0; i < WIDTH; i++) {
        float tmp = 0.f;
        for (int jj = 0; jj < 3; jj++)
            tmp += line_buf.access(i, jj) * weights[jj];
        output[j*WIDTH + i] = tmp;
    }
    line_buf.deqline();               // discard the oldest row
}
```

The horizontal pass reads each input element once from memory and writes each
blurred row into the on-chip line buffer. The vertical pass reads its 3-row
window from the line buffer, not from off-chip memory. The 4-row buffer lets
the producer enqueue row `j+3` while the consumer is still working on output
row `j`.

### (D) Arithmetic intensity of the hardware implementation

Off-chip traffic is now only the input read and the output write:

\[
(W+2)(H+2) + WH \approx 2WH\ \text{elements}
= 8WH\ \text{bytes}
\]

The arithmetic is still about \(12WH\) ops.

\[
\text{AI} = \frac{12WH}{8WH} = 1.5\ \text{ops/byte}
\]

**Answer: 1.5 ops/byte.**

### (E) Peak performance of the dual-core machine

At 1.5 ops/byte and 1 TB/s, bandwidth could supply 1.5 TFLOPS, but the
arithmetic peak is 1 TFLOPS. The program is now compute-bound.

**Answer: 1.0 TFLOPS.**

---

## Problem 2 — Two box blurs

### (A) Arithmetic intensity of the original program

Each convolution computes \(F^2\) multiply-adds per output pixel. Running two
convolutions back to back costs \(2F^2\) math ops per final output pixel.

Each element is transferred from memory exactly once (the cache holds the
\(F\cdot W\) rows needed by a convolution). Per final output pixel, the
elements transferred are:

- one input element read,
- one `temp` element written,
- one `temp` element read,
- one `output` element written.

That is 4 elements.

\[
\text{AI} = \frac{2F^2}{4} = \frac{F^2}{2}
\ \text{math ops per element}
\]

**Answer: \(F^2/2\) ops per element.**

### (B) Size of the `temp` allocation

To compute a `CHUNK_SIZE × CHUNK_SIZE` output chunk of the second convolution,
the second convolution needs a halo of \(F/2\) on each side. The required temp
region is therefore

\[
\boxed{(CHUNK\_SIZE + FILTER\_SIZE - 1)^2}
\]

elements. For `CHUNK_SIZE = 8`, `FILTER_SIZE = 5`, that is \(12 \times 12 =
144\) elements.

### (C) Arithmetic per output pixel with `CHUNK_SIZE = 8`, `FILTER_SIZE = 5`

- Computing the temp region: \((C+F-1)^2 = 12^2 = 144\) elements, each
  requiring \(F^2 = 25\) multiply-adds → \(25 \times 144 = 3600\) ops.
- Computing the output chunk: \(C^2 = 64\) pixels, each requiring \(F^2 = 25\)
  multiply-adds → \(25 \times 64 = 1600\) ops.

Total per chunk: \(3600 + 1600 = 5200\) ops. Per output pixel:

\[
\frac{5200}{64} = 81.25
\]

**Answer:**
\[
\frac{F^2\left[(C+F-1)^2 + C^2\right]}{C^2}
= \frac{25(144 + 64)}{64} = 81.25\ \text{ops/pixel}
\]

(The original program performs \(2F^2 = 50\) ops/pixel, so chunking increases
the arithmetic by 1.625×.)

### (D) Does chunking help if the original was compute-bound?

**No, it hurts.** The transformation recomputes the halo of the intermediate
image for every chunk, increasing the arithmetic from 50 to 81.25 ops per
output pixel. If the original program was already compute-bound, the extra
arithmetic directly increases execution time. Chunking only pays off when the
original program is bandwidth-bound and the reduction in off-chip traffic
outweighs the extra recomputation.

### (E) Why chunking can help in an energy-constrained setting

Chunking improves producer–consumer locality: the intermediate `temp` values
are produced and consumed on-chip instead of being written to and read back
from DRAM. Moving data to and from DRAM costs far more energy per byte than an
FP operation. Even when the extra arithmetic means no speedup, the reduction
in off-chip traffic can substantially reduce total energy.

---

## Problem 3 — Softmax on an AI accelerator

### (A) Arithmetic intensity of the EXP loop

Per element, EXP performs 10 FLOPs. The loop loads the element (4 bytes) and
stores the exponentiated value back to `A` (4 bytes), for 8 bytes of traffic.

\[
\text{AI} = \frac{10}{4+4} = 1.25\ \text{FLOP/byte}
\]

**Answer: 1.25 FLOP/byte.**

### (B) Execution time of the original code, \(N=1000\)

`A` has \(N^2 = 10^6\) elements = 4 MB.

**EXP loop:**

- Compute: \(10^6 \times 10 = 10^7\) FLOPs / \(10^7\) FLOP/s = 1.0 s.
- Memory: load 4 MB + store 4 MB = 8 MB / 10 MB/s = 0.8 s.
- Loop time (stages are serial): \(0.4 + 1.0 + 0.4 = 1.8\) s.

**Row-sum loop:**

- Compute: \(10^6 \times 1 = 10^6\) FLOPs / \(10^7\) FLOP/s = 0.1 s.
- Memory: load 4 MB / 10 MB/s = 0.4 s.
- Loop time: \(0.4 + 0.1 = 0.5\) s.

Total:

\[
1.8 + 0.5 = 2.3\ \text{s}
\]

**Answer: 2.3 seconds.**

### (C) Improved code (no metapipelining)

Fuse the two loops so each row is loaded once, exponentiated, summed, and
stored back. The row sum is computed from the on-chip tile, so the second pass
over `A` disappears.

```c
auto A = IO_REGION("A", (N, N), float);
auto B = O_REGION("B", (N), float);
auto a_tile_shape = std::vector<float>({1, N});

auto out_sum = BUFFER(N);          // length-N vector, on-chip
for (i = 0; i < N; i++) {
    auto a_tile = LOAD_TILE(A, i, a_tile_shape);  // one row
    auto out = EXP(a_tile);                       // 10 FLOPs/element
    out_sum[i] = row_sum(out);                    // 1 FLOP/element
    auto out_tile = BUFFER(out);
    STORE_TILE(A, i, out_tile);                   // write exp back to A
}
STORE_TILE(B, out_sum);            // final store (ignored in the timing)
```

Traffic per row: load 4 KB + store 4 KB. Total traffic over the whole program:
8 MB instead of 12 MB.

### (D) Execution time of the improved code

- Compute: \(10^6 \times 11 = 1.1 \times 10^7\) FLOPs / \(10^7\) FLOP/s = 1.1 s.
- Memory: 8 MB / 10 MB/s = 0.8 s.
- The stages are still serial within a row, so the per-row time is load 0.4 s
  total + compute 1.1 s + store 0.4 s = 1.9 s.

**Answer: 1.9 seconds.**

### (E) Metapipelined code

Use `METAPIPE` so the load of row `i+1`, the compute of row `i`, and the store
of row `i-1` overlap.

```c
auto A = IO_REGION("A", (N, N), float);
auto B = O_REGION("B", (N), float);
auto a_tile_shape = std::vector<float>({1, N});
auto out_sum = BUFFER(N);

METAPIPE(N, [&]() {
    auto a_tile = LOAD_TILE(A, i, a_tile_shape);
    auto out = EXP(a_tile);
    out_sum[i] = row_sum(out);
    auto out_tile = BUFFER(out);
    STORE_TILE(A, i, out_tile);
});
STORE_TILE(B, out_sum);
```

### (F) Execution time with metapipelining

The pipeline's throughput is set by its slowest stage:

- LOAD: 4 MB total / 10 MB/s = 0.4 s.
- EXP: \(10^7\) FLOPs / \(10^7\) FLOP/s = 1.0 s.
- row_sum: \(10^6\) FLOPs / \(10^7\) FLOP/s = 0.1 s.
- STORE: 4 MB / 10 MB/s = 0.4 s.

EXP and row_sum share the same 10 MFLOPS arithmetic unit, so the compute
stages together require 1.1 s and cannot overlap with each other. The memory
stages total 0.8 s and can overlap with compute. Thus:

\[
T = \max(1.1,\ 0.8) = 1.1\ \text{s}
\]

**Answer: 1.1 seconds** (compute-bound; the EXP/row-sum stages are the
bottleneck).

---

## Problem 4 — CUDA `sortOfExp`

This is the same kernel as Written Assignment 2, Problem 6.

### (A) Cycles per warp

Every warp of 32 threads contains four groups of 8; each group has at least one
`expValue = 8`, so the warp runs the loop 8 times.

Per iteration:

- `result *= baseValue`: 1 arithmetic cycle.
- `if (i < 2)` is uniform across the active lanes, so exactly one of
  `result *= 2.0f` and `result *= 4.0f` executes: 1 arithmetic cycle.

8 iterations × 2 cycles = 16 cycles. Add two loads and one store:

\[
16 + 2 + 1 = 19\ \text{cycles}
\]

**Answer: 19 cycles per warp.**

### (B) Memory bound or compute bound?

Using the given 30 cycles per warp:

- Warps: \(1024^3 / 32 = 33{,}554{,}432\).
- Compute: \(33{,}554{,}432 \times 30 / (8 \times 10^9) = 0.1258\) s.
- Traffic per thread: 4 + 4 + 4 = 12 bytes.
- Total traffic: \(1024^3 \times 12 = 12.885\) GB.
- Memory time at 32 GB/s: \(12.885/32 = 0.4027\) s.

The program is **bandwidth bound**. Utilization:

\[
\frac{0.1258}{0.4027} = 31.25\%
\]

The GPU waits on memory about \(68.75\%\) of the time.

**Answer: bandwidth bound; 0.403 s of memory time versus 0.126 s of compute;
31.25% utilization, about 69% waiting on memory.**

### (C) Hiding 75-cycle latency

Each warp is issue-busy for 30 cycles and then must wait up to 75 cycles for
its loads. Its loads feed the dependent loop, so the warp cannot issue its
remaining instructions during the wait; in steady state a warp's period is
`30 + 75 = 105` cycles and it supplies 30 cycles of issue. Equivalently its
issue duty cycle is `30/105`. To keep the single-issue core saturated, the
duty cycles of the resident warps must sum to at least 1:

\[
W \times \frac{30}{105} \ge 1
\quad\Longrightarrow\quad
W \ge 3.5
\]

so \(W = 4\) warps. (Using `75/30 = 2.5` alone would assume the warp's own work
overlaps the load latency, which this dependent loop does not.)

**Answer: 4 warps = 128 CUDA thread execution contexts.**

---

## Problem 5 — Data-parallel grid solver

### (A) Arithmetic intensity of the red-cell update

Each red cell performs:

- 4 additions and 1 multiply = 5 FP ops.
- 5 reads (`A[i-1,j]`, `A[i,j-1]`, `A[i,j]`, `A[i+1,j]`, `A[i,j+1]`) and 1
  write = 6 floats = 24 bytes.

\[
\text{AI} = \frac{5}{24} \approx 0.208\ \text{FLOP/byte}
\]

**Answer: \(5/24 \approx 0.21\) FLOP/byte.**

### (B) Tiled dataflow implementation

Tile shape: \(NN \times N = 100 \times 1000 = 100{,}000\) elements = 400 KB.

Per tile:

- LOAD: 400 KB / 4 MB/s = 0.1 s.
- STENCIL: \(100{,}000 \times 5 = 500{,}000\) FLOPs / 1 MFLOP/s = 0.5 s.
- STORE: 400 KB / 4 MB/s = 0.1 s.

Serial per tile: \(0.1 + 0.5 + 0.1 = 0.7\) s. There are \(N/NN = 10\) tiles per
iteration:

\[
10 \times 0.7 = 7\ \text{s}
\]

**Answer: 7 seconds per iteration of the `i` loop.**

### (C) Metapipelined implementation

With `METAPIPE`, the LOAD, STENCIL, and STORE stages of different tiles overlap.
The pipeline throughput is limited by the slowest stage, which is STENCIL at
0.5 s per tile:

\[
10 \times 0.5 = 5\ \text{s}
\]

(plus a small pipeline fill/drain of about two stages, which is negligible for
10 tiles).

**Answer: about 5 seconds.** The STENCIL (compute) stage is the bottleneck;
loads and stores are hidden behind it.
