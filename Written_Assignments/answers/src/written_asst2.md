# Written Assignment 2 — To Fuse or Not to Fuse

Answers to the graded problems (Problems 1–6). The practice problems are not
included.

---

## Problem 1 — Fusion and arithmetic intensity

### (A) Can an infinite-core machine give 20×?

The sequential program performs

\[
N(5 + 4 + 1 + 1 + 4) = 15N
\]

floating-point operations. The third loop

```c
for (int i=0; i<N; i++)
    maxValue = max(maxValue, c[i]);
```

is a **sequential reduction**: it cannot be parallelized without changing the
code (for example, by using per-thread partial maxima plus a final combine). It
accounts for \(N\) of the \(15N\) operations.

By Amdahl's law, even with an infinite number of cores the parallel part takes
zero time and the sequential part still takes \(N\) operations. The maximum
speedup is therefore

\[
\frac{15N}{N} = 15
\]

**Answer: No. 20× is impossible; the maximum possible speedup is 15×.**

### (B) Rewrite for the 10-core, 4 GB/s machine

The machine is bandwidth-limited: 4 GB/s and 10 cores at 1 GHz give at most
\(4\times10^9/4 = 10^9\) floats/s, while the cores can execute \(10^{10}\) FP
ops/s. We should therefore minimize bytes moved, even at the cost of
recomputing arithmetic.

The key dependency is that `maxValue` must be known before the division in
loop 4. We cannot fuse loops 4–5 into the first pass. However, we can fuse
loops 1 and 2 (and the max reduction) into one pass, and fuse loops 4 and 5 into
a second pass. To avoid storing and re-reading the intermediate array `c`, we
**recompute** `f1` and `f2` in the second pass.

```c
// Pass 1: read a[] once; compute c on the fly; reduce the maximum.
// Each thread keeps a private maximum and does one atomicMax at the end.
parallel_for (int i=0; i<N; i++) {
    float b = f1(a[i]);              // 5 ops
    float c = f2(a[i], b);           // 4 ops
    threadLocalMax = max(threadLocalMax, c);
}
atomicMax(&maxValue, threadLocalMax);   // once per thread

// Pass 2: read a[] again, recompute b and c, then divide and apply f3.
parallel_for (int i=0; i<N; i++) {
    float b = f1(a[i]);              // 5 ops
    float c = f2(a[i], b);           // 4 ops
    float d = c / maxValue;          // 1 op
    e[i] = f3(d);                    // 4 ops
}
```

Memory traffic (4 bytes per float):

- Pass 1 reads `a`: \(4N\) bytes.
- Pass 2 reads `a` and writes `e`: \(8N\) bytes.
- Total: \(12N\) bytes = 12 GB for \(N=10^9\).

At 4 GB/s:

\[
\frac{12 \times 10^9\ \text{bytes}}{4 \times 10^9\ \text{bytes/s}}
= 3\ \text{s}
\]

The arithmetic is \(10N\) ops in pass 1 (5 for `f1`, 4 for `f2`, 1 for the
maximum) and \(14N\) ops in pass 2, for \(24N\) ops total. At \(10^{10}\) ops/s
that is 2.4 s, so the program is indeed bandwidth-bound.

**Answer: about 3 seconds.**

(Storing `c` instead of recomputing it would cost 16 GB of traffic, or 4 s, so
recomputation is better.)

---

## Problem 2 — SPMD and SIMD

### (A) Worst-case SIMD utilization

The three possible paths through the code are:

- **N (negative):** `input <= 0` → `x *= -1.0` → **1 op**.
- **M (middle):** `0 < input < 10` → `x *= 2.0; x -= 6.0` → **2 ops**.
- **H (high):** `input >= 10` → `x *= 2.0; x = x*x + x` → **3 ops**.

When a gang contains lanes from more than one path, the masked instructions of
all taken paths execute. To make utilization as low as possible, put as many
lanes as possible on the cheapest path while still forcing both branches of the
inner `if` to execute. With 8 lanes, choose

- 6 lanes with `input <= 0` (path N),
- 1 lane with `0 < input < 10` (path M),
- 1 lane with `input >= 10` (path H).

The gang executes:

1. `x *= 2.0` for the two positive lanes (1 cycle),
2. `x -= 6.0` for the M lane (1 cycle),
3. `x = x*x + x` for the H lane (2 cycles),
4. `x *= -1.0` for the six N lanes (1 cycle).

Total: \(1+1+2+1 = 5\) instruction cycles. Issued lane-slots:
\(5 \times 8 = 40\). Useful lane-ops:

\[
6\cdot1 + 1\cdot2 + 1\cdot3 = 11
\]

\[
\text{Utilization} = \frac{11}{40} = 27.5\%
\]

**Answer: 6 lanes ≤ 0, 1 lane in (0,10), 1 lane ≥ 10 gives \(11/40 = 27.5\%\).**

(If an input is restricted to only two of the three paths, the worst two-path
case is 7 negative lanes plus 1 high lane: 4 cycles, 10 useful lane-ops,
\(10/32 = 5/16 = 31.25\%\). The three-path input above is worse.)

### (B) Random tree walk in CUDA

The tree is **complete** and has depth 10, so every root-to-leaf path has the
same length. Consequently every thread executes exactly 10 iterations of the
`while` loop and all 32 lanes of a warp are always at the same depth. The loop
trip count is therefore *uniform across the warp*: there is no divergence from
threads taking paths of different lengths (this is the point of the
"complete tree" assumption).

The only divergence is the branch

```c
if (x) n = n->left; else n = n->right;
```

because each thread computes its own random `x`. On average about 16 lanes go
left and 16 go right, so the SIMT machine serializes the two assignments and
executes each with roughly half its lanes active. Thus:

- `value = max(value, n->value)`, `randBool()`, and the loop test are executed
  by all 32 lanes → **100% utilization** (the `max` is a gather, but all lanes
  still do useful work).
- The two pointer-assignment instructions are each **~50% utilized**.

Counting \(U\) uniform instructions and the 2 branch instructions per
iteration, the kernel-wide utilization is

\[
\frac{U\cdot 32 + 2\cdot 16}{(U+2)\cdot 32}
= \frac{U+1}{U+2}.
\]

With \(U=3\) (max, `randBool`, loop test) this is \(4/5 = 80\%\); with \(U=2\)
it is \(3/4 = 75\%\).

**Answer: the kernel is *not* badly divergent.** The control flow is uniform
(complete tree ⇒ equal number of iterations), and only the left/right branch
serializes, at ~50% lane utilization. The overall SIMD utilization is about
\(75\text{–}83\%\) (roughly 80%), not 50%.

---

## Problem 3 — A barrier instead of locks

### (A) Performance problem

Every increment of every bin acquires the same global lock. All four threads
contend for that one lock on every input element, so the critical section is
serialized. The lock's cache line also ping-pongs between the four cores
(MSI invalidations), adding coherence traffic. The result is little or no
speedup even though the work is well distributed.

### (B) Lock-free histogram with one barrier

Give each thread a private histogram. Each thread updates only its own copy
with ordinary (non-atomic) increments. After one barrier, the threads (or
thread 0) merge the private histograms into the global `bins` array. Pad each
private histogram to a cache line to avoid false sharing.

```c
const int NUM_THREADS = 4;
int data[N];
int bins[10];
int local[NUM_THREADS][16];   // 10 useful bins, padded to 64 bytes

void run(int threadId) {
    int elsPerThread = N / NUM_THREADS;
    int start = threadId * elsPerThread;
    int end = start + elsPerThread;

    for (int b = 0; b < 10; b++)
        local[threadId][b] = 0;

    for (int i = start; i < end; i++) {
        int binId = data[i] / 10;
        local[threadId][binId]++;       // no lock
    }

    barrier();                          // the only barrier

    // Merge.  Each thread can merge a subset of the bins, or thread 0 can
    // merge all of them; either way no locks are needed after the barrier.
    if (threadId == 0) {
        for (int b = 0; b < 10; b++) {
            bins[b] = 0;
            for (int t = 0; t < NUM_THREADS; t++)
                bins[b] += local[t][b];
        }
    }
}
```

The only synchronization is the single `barrier()`. Each input element is
touched exactly once, and the private histograms remove both lock contention
and false sharing.

---

## Problem 4 — Data-parallel graph operations

### (A) `segmentStarts`

Initialize a length-`NUM_EDGES` array to zero, then scatter a 1 into each
vertex's first edge position. The first `NUM_VERTS` entries of `edgeStarts` are
exactly those positions.

```c
int ones[NUM_VERTS];
allOnes(ones, NUM_VERTS);

int segmentStarts[NUM_EDGES];
allZeros(segmentStarts, NUM_EDGES);

scatter(ones, edgeStarts, segmentStarts, NUM_VERTS);
```

For the example, `edgeStarts = {0,3,5,7,8}`, so positions 0, 3, 5, 7 receive 1
and the result is `[1,0,0,1,0,1,0,1]`.

### (B) `vertSums`

1. Gather each edge's neighbor value: for edge `e`, `edgeValues[e] =
   vertValues[edges[e]]`.
2. Inclusive segmented scan over the edge array. The last element of each
   segment is that vertex's sum.
3. The last edge of vertex `v` is at index `edgeStarts[v+1] - 1`. Compute those
   indices with `shiftLeft` and a map that subtracts 1, then gather them.

```c
float edgeValues[NUM_EDGES];
gather(vertValues, edges, edgeValues, NUM_EDGES);

float segSums[NUM_EDGES];
segmentedScan(edgeValues, segmentStarts, segSums, NUM_EDGES);

int ends[NUM_VERTS];
shiftLeft(edgeStarts, ends, NUM_VERTS + 1);   // ends[v] = edgeStarts[v+1]

int f(int x) { return x - 1; }
int last[NUM_VERTS];
last = map(f, ends);                           // last[v] = edgeStarts[v+1]-1

float vertSums[NUM_VERTS];
gather(segSums, last, vertSums, NUM_VERTS);
```

### (C) `newVertValues`

The number of edges leaving vertex `v` is
`edgeStarts[v+1] - edgeStarts[v]`. Compute the starts and ends as arrays, take
their element-wise difference, and divide `vertSums` by it.

```c
int starts[NUM_VERTS];
for (int v = 0; v < NUM_VERTS; v++)
    starts[v] = edgeStarts[v];

int ends[NUM_VERTS];
shiftLeft(edgeStarts, ends, NUM_VERTS + 1);

int counts[NUM_VERTS] = ends - starts;         // element-wise subtract
float newVertValues[NUM_VERTS] = vertSums / counts;  // element-wise divide
```

---

## Problem 5 — Particle simulation

### (A) Halve the number of locks

The original code locks `particles[i]` and `particles[j]` for every pair
`(i,j)`. The lock on `particles[i]` does not change during the inner `j` loop,
so hoist it outside the loop and hold it for the whole inner loop. Only the
`j` lock remains inside.

```c
for (int i = start; i < end; i++) {
    lock(particles[i].l);                 // one lock per i, not per pair
    for (int j = i + 1; j < N; j++) {
        float force = gravity(i, j);
        particles[i] += force;            // protected by the i lock
        lock(particles[j].l);
        particles[j] += force;
        unlock(particles[j].l);
    }
    unlock(particles[i].l);
}
```

The number of lock/unlock pairs drops from \(N^2\) (two per pair) to about
\(N^2/2\) (one `j` lock per pair). The `i` locks are acquired in increasing
index order, so this does not introduce a lock-order deadlock.

### (B) The other major performance problem

The work is badly imbalanced. Thread 0 handles \(i\in[0,N/2)\) and performs

\[
\sum_{i=0}^{N/2-1}(N-i-1) \approx \frac{3N^2}{8}
\]

pair computations, while thread 1 handles \(i\in[N/2,N)\) and performs only
about \(N^2/8\). Thread 0 does **three times** as much work as thread 1, so the
two-core speedup is at most

\[
\frac{N^2/2}{3N^2/8} = \frac{4}{3} \approx 1.33\times
\]

instead of 2×.

**Solution:** assign outer-loop iterations to threads cyclically (or
dynamically), so each thread gets a mix of short and long inner loops:

```c
for (int i = threadId; i < N; i += numThreads) {
    for (int j = i + 1; j < N; j++) {
        // ... same body ...
    }
}
```

With cyclic assignment, each thread receives roughly half of the total
\(\sum_i (N-i)\) work. A dynamic work queue over `i` (or over blocks of `i`)
also balances the load.

---

## Problem 6 — CUDA `sortOfExp`

### (A) Cycles per warp

A warp has 32 consecutive threads. The `inputExps` values are random in
`[1,8]`, and every group of 8 contains at least one 8. A warp contains four
such groups, so the maximum `expValue` in every warp is 8. The warp therefore
executes the loop body 8 times, with some lanes masked off in the later
iterations.

Per loop iteration:

- `result *= baseValue`: 1 arithmetic cycle.
- The `if (i < 2)` test is uniform across the active lanes for a given `i`, so
  exactly one of `result *= 2.0f` and `result *= 4.0f` executes: 1 more
  arithmetic cycle.

So each iteration costs 2 cycles, and 8 iterations cost 16 cycles. Add the two
loads (`inputExps`, `inputValues`) and the one store:

\[
16 + 2 + 1 = 19\ \text{cycles}
\]

**Answer: 19 cycles per warp.**

### (B) Memory bound or compute bound?

Use the given 30 cycles per warp. The number of warps is

\[
\frac{1024^3}{32} = 33{,}554{,}432
\]

Compute time (8 cores, 1 GHz):

\[
\frac{33{,}554{,}432 \times 30}{8 \times 10^9}
= 0.1258\ \text{s}
\]

Memory traffic per thread: 4 bytes for `inputExps`, 4 bytes for `inputValues`,
4 bytes for the store = 12 bytes. Total:

\[
1024^3 \times 12 = 12.885\ \text{GB}
\]

At 32 GB/s:

\[
\frac{12.885 \times 10^9}{32 \times 10^9} = 0.4027\ \text{s}
\]

The memory time is much larger, so the program is **bandwidth bound**.

\[
\text{Utilization} = \frac{0.1258}{0.4027} \approx 0.3125 = 31.25\%
\]

The GPU waits on memory about \(1 - 0.3125 = 68.75\%\) of the time.

**Answer: bandwidth bound; about 0.403 s versus 0.126 s of compute; 31.25%
utilization and about 69% of the time waiting on memory.**

### (C) Hiding 75-cycle latency

Each warp has 30 cycles of work and then must wait up to 75 cycles for its
loads. Its loads feed the dependent loop, so the warp cannot issue its remaining
instructions until the load returns; in steady state a warp's period is
`30 + 75 = 105` cycles and it supplies 30 cycles of issue. To keep the core
busy:

\[
W \times 30 \ge 75 + 30 = 105 \quad\Longrightarrow\quad W \ge 3.5
\]

so at least 4 warps are needed. (The `+30` is the warp's own issue work; using
only `75/30 = 2.5` would assume the work overlaps the load latency, which this
dependent loop does not.)

**Answer: 4 warps, i.e. \(4 \times 32 = 128\) CUDA thread execution contexts.**
