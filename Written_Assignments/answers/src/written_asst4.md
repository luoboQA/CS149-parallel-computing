# Written Assignment 4 — Coherence, Consistency, and Locks

Answers to the graded problems (Problems 1–4). The practice problems are not
included.

---

## Problem 1 — MSI coherence warm-up

Each cache holds both `X` and `Y`. `[MISS]`/`[HIT]` describes the access that
caused the row.

| Operation | P0 `X` | P1 `X` | P0 `Y` | P1 `Y` |
|---|---|---|---|---|
| P0 LOAD X | S [MISS] | I | I | I |
| P0 LOAD Y | S | I | S [MISS] | I |
| P1 LOAD Y | S | I | S | S [MISS] |
| P1 LOAD Y | S | I | S | S [HIT] |
| P1 STORE Y | S | I | I | M [HIT / upgrade] |
| P0 STORE Y | S | I | M [MISS] | I |
| P0 LOAD X | S [HIT] | I | M | I |
| P1 STORE X | I | M [MISS] | M | I |
| P0 LOAD X | S [MISS] | S | M | I |

Explanation of the interesting rows:

- **P1 STORE Y:** P1 already has `Y` in S. A store must obtain exclusive
  ownership, so P1 issues `BusRdX`; P0 invalidates its copy and P1 moves S→M.
- **P0 STORE Y:** P0 has `Y` in I and P1 has it in M. P0's `BusRdX` makes P1
  write back the dirty line and invalidate; P0 receives M.
- **P1 STORE X:** P1 has `X` in I and P0 has it in S. P1's `BusRdX` invalidates
  P0 and P1 moves to M.
- **P0 LOAD X:** P0 misses (I) and P1 has `X` in M. P1 supplies the data, writes
  it back, and both caches end in S.

---

## Problem 2 — LL/SC and cache coherence

### (A) Difference from invalidation-based coherence

An invalidation-based protocol such as MSI is **per cache line** and
**decentralized**. Each cache keeps a state (I/S/M) for every line it holds and
snoops the bus. Readers can share a line in S and proceed independently;
a writer broadcasts `BusRdX` and all sharers invalidate in parallel. There is
no global lock word and no global reader count.

The read–write lock above instead uses a single lock variable
(`is_write_locked`) plus a shared counter (`num_readers`). Every reader must
atomically increment the counter, and a writer must poll the counter until it
reaches zero.

Two reasons a read–write-lock style implementation of coherence would be
difficult:

1. **Per-access serialization / overhead.** A memory access would have to
   perform one or more atomic LL/SC operations on the lock word and the reader
   counter. Every read would contend on the single `num_readers` cache line,
   so reads that MSI allows to proceed in parallel in S would serialize.
2. **No per-cache sharer information.** MSI knows which caches share a line
   (through snooping) and can invalidate them directly. The lock implementation
   only has a count; a writer cannot invalidate or identify the actual readers,
   and must wait for all of them to decrement the counter. It also has no
   notion of a cache line's state, so it cannot distinguish "shared" from
   "exclusive" ownership.

### (B) LL/SC table for `read_unlock`

`read_unlock` atomically decrements `num_readers`. The table below shows the
sequence; a failed SC does not change the value.

| P0 | P1 | P2 | Bus transactions | Cache states | Data comes from |
|---|---|---|---|---|---|
| LL | LL | LL | P0:RD, P1:RD, P2:RD | P0:S, P1:S, P2:S | Memory |
| SC | SC | SC | P0:BusRdX (P1, P2 invalidate) | P0:M, P1:I, P2:I | P0 (local write) |
| — | LL | LL | P1:RD, P2:RD | P0:S, P1:S, P2:S | P0's cache (was M) |
| — | SC | SC | P1:BusRdX (P0, P2 invalidate) | P0:I, P1:M, P2:I | P1 (local write) |
| — | — | LL | P2:RD | P0:I, P1:S, P2:S | P1's cache (was M) |
| — | — | SC | P2:BusRdX (P1 invalidates) | P0:I, P1:I, P2:M | P2 (local write) |

Notes:

- In the first SC row all three processors have valid reservations. Their SCs
  conflict; the lowest-numbered processor (P0) wins, its `BusRdX` invalidates
  P1 and P2, and P1/P2's SCs fail.
- The same rule applies in the second SC row: P1 wins over P2.
- An LL on a line that is already in M is a local read hit; the cache keeps the
  line in M. A later LL from another processor causes a `BusRd`, and the M
  cache supplies the data and transitions to S.

---

## Problem 3 — Coherence, consistency, and locks

### (A) Why the lock holder may not have the line in M

A `CAS` is a write from the coherence protocol's point of view, even when it
fails. While a thread holds the lock, the other threads are spinning on
`CAS(lock, 0, 1)`. Each failed CAS still issues a `BusRdX` (it must obtain
exclusive ownership to attempt the write), which invalidates the holder's copy
and brings the lock line into the spinning processor's cache in M. The holder
does not touch the lock variable again until `unlock`, so its cache line can
remain in I while the thread still logically owns the lock. The line may
therefore be in M in a spinner's cache, not in the holder's cache.

### (B) Why thread 2 can observe `x = 0`

The system relaxes both write-after-write and read-after-write ordering.

- **WAW:** Thread 1's `unlock` writes `l = 0`. With WAW relaxation, that store
  can become visible before thread 1's earlier store `x = x + 1`. Thus thread 2
  can see the lock as free while the increment to `x` is still sitting in a
  store buffer or otherwise not visible.
- **RAW:** Thread 2's read of `x` can be reordered before its lock acquisition
  (the read of `l` / the CAS). Even after it acquires the lock, the load of `x`
  may have been hoisted above the acquire.

Either effect (and certainly both together) lets thread 2 enter the critical
section and read the stale value `x = 0`, even though thread 1's increment
logically happened first. The fix is to use release semantics on `unlock` and
acquire semantics on `lock` (for example, a release fence/store before
`unlock` and an acquire fence/load after `lock`).

---

## Problem 4 — Two threads and a doubly linked list

The list is `0 ↔ 10 ↔ 25 ↔ 30 ↔ 75`. `insert_head` traverses forward from the
head; `insert_tail` traverses backward from the tail. There are no deletes.

### (A) `insert_head(8)` and `insert_tail(27)`

**Correct for all interleavings.** Thread 1 inserts 8 into the gap between 0
and 10; thread 2 inserts 27 into the gap between 25 and 30. The two operations
touch disjoint nodes and disjoint `next`/`prev` pointers. Whichever order the
individual link updates occur in, the final list is

```
0 ↔ 8 ↔ 10 ↔ 25 ↔ 27 ↔ 30 ↔ 75
```

### (B) `insert_head(27)` and `insert_tail(26)`

**Not correct for all interleavings.** Both values belong in the same gap,
between 25 and 30. Let thread 1 create node `n1` for 27 and thread 2 create
node `n2` for 26. One possible interleaving is:

1. T1 reads `cur = 25`, `cur->next = 30`; sets `n1->next = 30`,
   `n1->prev = 25`.
2. T2 reads `cur = 30`, `cur->prev = 25`; sets `n2->next = 30`,
   `n2->prev = 25`.
3. T1 sets `30->prev = n1`.
4. T2 sets `30->prev = n2` (overwrites T1's link).
5. T1 sets `25->next = n1`.
6. T2 sets `25->next = n2` (overwrites T1's link).

The result is

```
25 ↔ n2 ↔ 30
```

with `n1` orphaned: the node containing 27 is lost. A different interleaving
can leave the forward and backward links inconsistent (for example,
`25->next = n1` but `30->prev = n2`), so a backward traversal skips `n1`.
Either way, the list is corrupted and one insertion is lost.

### (C) 1-2-1 hand-over-hand locking

With hand-over-hand locking, thread 1 (insert 27, forward) holds the lock on
25 and tries to acquire the lock on 30. Thread 2 (insert 26, backward) holds
the lock on 30 and tries to acquire the lock on 25.

```
T1: holds 25, waits for 30
T2: holds 30, waits for 25
```

This is a classic **deadlock** caused by acquiring the two locks in opposite
orders.

### (D) `trylock` solution for `insert_head`

Use `trylock` for the second lock. If it fails, release the first lock and
retry at the same node; do **not** restart from the head. Because there are no
deletes, the current node cannot disappear. After reacquiring it, re-read its
`next` pointer, since another thread may have inserted a node in the gap while
the lock was released. This preserves forward progress and avoids the
lock-order deadlock.

```c
void insert_head(int value) {
    Node* prev = head;
    lock(prev);

    while (true) {
        Node* next = prev->next;

        // Is the new value supposed to go between prev and next?
        if (value > prev->value && value <= next->value) {
            if (trylock(next)) {
                // We hold prev and next.  prev was locked the whole time,
                // so prev->next is still next.
                Node* n = new Node;
                n->value = value;
                n->next = next;
                n->prev = prev;
                next->prev = n;
                prev->next = n;
                unlock(next);
                unlock(prev);
                return;
            } else {
                // next is held by another thread (e.g. insert_tail).
                // Release prev so that thread can make progress, then
                // reacquire prev and re-check the (possibly changed) gap.
                unlock(prev);
                lock(prev);
                continue;       // re-read prev->next; do not restart
            }
        }

        // Advance one node.  Use trylock for the next node as well so that
        // we never hold prev while blocking on a node that is waiting for
        // prev.
        if (trylock(next)) {
            unlock(prev);
            prev = next;
        } else {
            unlock(prev);
            lock(prev);         // reacquire the same node
            continue;           // re-read prev->next
        }
    }
}
```

Key points:

- The insertion always holds both the predecessor and successor locks, as
  required.
- The traversal never restarts from the head; it only reacquires the current
  node.
- `trylock` breaks the circular wait: a thread never blocks while holding a
  lock that the other thread needs. It backs off, releases its lock, and lets
  the other thread finish.
- Because there are no deletes, `prev` remains a valid node. Re-reading
  `prev->next` after reacquiring handles any insertions that happened while the
  lock was released.
- Livelock is possible in principle, but the problem explicitly says not to
  worry about it.
