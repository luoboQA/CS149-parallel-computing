# Written Assignment 1 — Hardware Basics

Answers to the graded problems (Problems 1–5). The practice problems are not
included.

---

## Problem 1 — Peak throughput

**(A)** Each core completes one scalar FP operation per clock at 1 GHz, so each
core delivers 1 GFLOP/s. With three cores:

\[
3 \times 10^9 = 3\ \text{GFLOP/s}
\]

**Answer: 3 GFLOP/s.**

**(B)** An 8-wide SIMD instruction is one instruction that does 8 FP operations.
Each core can complete one such instruction per clock:

\[
3\ \text{cores} \times 10^9\ \text{clocks/s} \times 8\ \text{ops/clock}
= 24\ \text{GFLOP/s}
\]

**Answer: 24 GFLOP/s.**

**(C)** Hardware threads do **not** increase peak arithmetic throughput. They
only provide more independent work to hide latency. The core can still issue
(complete) at most one SIMD instruction per clock, and all four contexts share
the same execution units.

**Answer: 24 GFLOP/s.**

**(D)** The core can now complete one scalar op **and** one 8-wide SIMD
instruction in the same clock, from the same thread. That is 9 FP operations per
clock per core:

\[
3 \times 10^9 \times (1 + 8) = 27\ \text{GFLOP/s}
\]

**Answer: 27 GFLOP/s.**

---

## Problem 2 — Dependencies and superscalar execution

### (A) Dependency graph

The true (read-after-write) data dependences are:

| Producer | Consumer | Register/value |
|---|---|---|
| 1 | 3 | `R2` produced by ADD, read by instruction 3 |
| 2 | 3 | `R3` produced by MUL, read by instruction 3 |
| 1 | 5 | `R2` produced by instruction 1, read by instruction 5 |
| 3 | 5 | `R3` produced by instruction 3, read by instruction 5 |
| 3 | 6 | `R3` produced by instruction 3, read by instruction 6 |
| 4 | 6 | `R4` produced by SUB, read by instruction 6 |
| 5 | 7 | `R2` produced by instruction 5, read by instruction 7 |
| 6 | 7 | `R3` produced by instruction 6, read by instruction 7 |
| 4 | 8 | `R4` produced by SUB, read by instruction 8 |
| 7 | 9 | `R2` produced by instruction 7, read by instruction 9 |
| 8 | 9 | `R4` produced by instruction 8, read by instruction 9 |

So the graph's edges are
`1→3, 2→3, 1→5, 3→5, 3→6, 4→6, 5→7, 6→7, 4→8, 7→9, 8→9`.

Instructions 1, 2, and 4 are the roots; instruction 9 is the only sink.
(WAW/WAR dependences are register-name dependences and are removed by
register renaming in an out-of-order machine, so they are not part of the
true data-dependence graph.)

### (B) Minimum schedule

The processor is three-way superscalar, but **all instructions that begin in the
same clock must be MULs**. MULs have latency 2; the ADD has latency 1. The DAG
has nodes 1 (ADD) and 2–10 (MUL).

- **Clock 1:** start the three independent MULs `{2, 4, 5}`. (Instruction 1 is
  an ADD, so it cannot share a clock with them.)
- **Clock 2:** start the ADD `{1}` alone.
- **Clock 3:** `3` depends on `2` (started at clock 1, ready at clock 3) and on
  `1` (started at clock 2, ready at clock 3). `7` depends on `4` (clock 1,
  ready at clock 3). Start `{3, 7}`.
- **Clock 4:** nothing is ready (`6` needs `3` at clock 3 + 2 = clock 5; `8`
  needs `6` and `7`; `9` needs `6`).
- **Clock 5:** start `{6}`.
- **Clock 6:** nothing (`8` needs `6` at clock 5 + 2 = clock 7; `9` needs `6`
  at clock 7).
- **Clock 7:** start `{8, 9}`.
- **Clock 8:** nothing (`10` needs `8` and `9` at clock 7 + 2 = clock 9).
- **Clock 9:** start `{10}`.
- **Clock 10:** instruction 10 completes (MUL latency 2).

| Clock | Instructions that begin |
|---|---|
| 1 | 2, 4, 5 |
| 2 | 1 |
| 3 | 3, 7 |
| 4 | — |
| 5 | 6 |
| 6 | — |
| 7 | 8, 9 |
| 8 | — |
| 9 | 10 |
| 10 | — (10 completes) |

**Minimum number of cycles: 10.** The last MUL begins in cycle 9 and, because
MUL latency is two cycles, completes at the end of cycle 10.

### (C) Is 5-way superscalar useful?

**No.** The limiting factor is the program's instruction-level parallelism
(ILP), not the fetch width. The longest dependence chain
(`2 → 3 → 6 → 9 → 10`) forces instruction 10 to begin no earlier than cycle 9,
and at most three independent MULs are ever ready in the same clock. A 5-wide
machine would still have to wait for the same dependences and would not reduce
the 10-cycle schedule. More width only helps when there are more independent
instructions available to issue.

---

## Problem 3 — Exam-grading pipeline

**(A)** The stages have throughputs:

- Q1: 2 CAs, 3 minutes per exam each → \(2/3\) exam/min.
- Q2: 3 CAs, 1 minute per exam each → \(3\) exams/min.
- Q3–Q7: 1 CA each, 1 minute per exam → \(1\) exam/min each.

The bottleneck is Q1, so the steady-state throughput is

\[
\boxed{2/3\ \text{exams/min} \approx 0.667\ \text{exams/min}}
\]

**(B)** Once a Q1 grader starts an exam, that exam must pass through Q1 (3 min)
and then Q2–Q7 (six stages × 1 min):

\[
3 + 6 = 9\ \text{minutes}
\]

**Answer: 9 minutes.**

---

## Problem 4 — Hardware multithreading and caches

The function performs, for each element, one load, `ITERS = 10` dependent
multiplies, and one store. The two threads split the `N` elements.

### (A) `N = 1 billion`

Each thread's working set is \(5\times10^8\) floats \(=2\) GB for the input
(and another 2 GB for the output). The 16 MB cache cannot hold it, and the
outer loop repeats the same 2 GB array 1000 times. Therefore essentially every
load is a cache miss, with 50-cycle latency.

Per element, a thread has 10 cycles of arithmetic and 50 cycles of load
latency. With two hardware contexts, one thread can compute while the other is
stalled. In steady state the core can issue work during

\[
2 \times 10 = 20
\]

of every \(50+10 = 60\) cycles (the 60-cycle period is one element's load
latency plus that thread's own 10 arithmetic cycles):

\[
\frac{20}{60} = \frac{1}{3} \approx 33.3\%
\]

**Answer: \(1/3\) (about 33.3%) utilization.**

### (B) `N = 1 million`

Now the input and output together are \(2 \times 10^6\) floats \(= 8\) MB, which
fits in the 16 MB cache. After the first pass, every access is a cache hit with
zero latency, so the core is compute-bound at essentially 100% utilization.
Reducing memory latency from 50 to 20 cycles would therefore give **no
benefit**. Increasing the clock rate by 25% increases the compute throughput by
25%.

**Choose the 25% clock-rate increase; it gives 25% higher performance.**

---

## Problem 5 — SIMD divergence

The 13-row pattern is a diagonal band of dark pixels: in row \(r\) (0-indexed
within the 13-row chunk), the dark pixels are columns \(r, r+1, r+2, r+3\).
Each row has 4 dark pixels (value 0.0, `bar`, 10 cycles) and 12 white pixels
(value 1.0, `foo`, 1 cycle).

The gang size is 4, so each row is processed by four gangs:
columns `[0–3]`, `[4–7]`, `[8–11]`, `[12–15]`.

### (A) Total clocks

For a row:

- If \(r \bmod 4 = 0\), the 4-dark-pixel run exactly matches one gang. That
  gang runs only `bar` (10 cycles); the other three gangs run only `foo`
  (1 cycle each). Row cost: \(10 + 3 = 13\) cycles.
- Otherwise the dark run straddles two adjacent gangs. Each of those two gangs
  contains both dark and white lanes, so it executes both `foo` and `bar`
  (1 + 10 = 11 cycles). The other two gangs run only `foo` (1 cycle each).
  Row cost: \(11 + 11 + 1 + 1 = 24\) cycles.

In 13 rows, \(r = 0,4,8,12\) are aligned (4 rows) and the other 9 are
misaligned:

\[
4 \times 13 + 9 \times 24 = 52 + 216 = 268\ \text{cycles per 13 rows}
\]

For \(N\) rows (\(N\) a multiple of 13):

\[
\boxed{\frac{268N}{13}\ \text{clocks}}
\]

### (B) SIMD utilization

Useful arithmetic per 13-row chunk:

- White pixels: \(13 \times 12 = 156\), each 1 op → 156 ops.
- Dark pixels: \(13 \times 4 = 52\), each 10 ops → 520 ops.
- Total useful: \(156 + 520 = 676\) lane-ops.

Issued lane-slots: 4 lanes × 268 cycles = 1072 lane-cycles.

\[
\text{Utilization} = \frac{676}{1072}
= \frac{169}{268} \approx 0.6306
\]

**Answer: \(676/1072 \approx 63.1\%\).**
