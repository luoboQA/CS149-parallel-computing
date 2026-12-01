# Assignment 2: Building a Task Execution Library

The original handout is
[here](../../Programming_Assignments/asst2/README.md).

Below are the implementation notes and answers for Part A and Part B. All of
the code is in `part_a/tasksys.{h,cpp}` and `part_b/tasksys.{h,cpp}`; the
custom test is in `tests/tests.h` and registered in `tests/main.cpp`.

## Part A — Bulk task launches

Part A implements the four task systems declared in `tasksys.h`.

### `TaskSystemSerial`

Runs the tasks one at a time in the calling thread:

```cpp
for (int i = 0; i < num_total_tasks; i++)
    runnable->runTask(i, num_total_tasks);
```

### `TaskSystemParallelSpawn`

Every `run()` call spawns `min(num_threads, num_total_tasks) - 1` helper
threads. The calling thread also works, so the total number of workers is
`min(num_threads, num_total_tasks)`.

Tasks are assigned dynamically with an atomic counter:

```cpp
std::atomic<int> nextTask(0);
auto worker = [&]() {
    while (true) {
        int task = nextTask.fetch_add(1);
        if (task >= num_total_tasks) break;
        runnable->runTask(task, num_total_tasks);
    }
};
```

Dynamic assignment balances tasks that have different costs, at the price of
spawning and joining threads on every launch.

### `TaskSystemParallelThreadPoolSpinning`

A persistent pool of `num_threads` worker threads is created in the
constructor. Each `run()` publishes the runnable, the task count, and a shared
atomic task index, then the calling thread participates as a worker while the
pool spins on the shared state. The last worker to finish clears
`workAvailable_`. There are no condition variables, so wake-up latency is very
low, but idle workers burn CPU time.

### `TaskSystemParallelThreadPoolSleeping`

The same pool structure, but workers sleep on a condition variable:

- `workCV_` wakes workers when a new bulk launch is available.
- `doneCV_` wakes the calling thread when `tasksCompleted_ == numTotalTasks_`.
- The task index is protected by the mutex; each worker takes the next index
  under the lock, releases the lock, runs the task, and reacquires the lock to
  update the completion count.

This is the version the assignment asks students to optimize. It is the best
choice for large tasks; for very small tasks the condition-variable wake-up
cost can dominate (this is visible in the `super_light` results below).

## Part B — Dependency-aware asynchronous execution

Part B adds `runAsyncWithDeps()` and `sync()`. A launch is represented by a
`BulkLaunch` record:

```cpp
struct BulkLaunch {
    TaskID id;
    IRunnable* runnable;
    int num_total_tasks;
    int tasks_remaining;
    int pending_deps;
    bool complete;
    std::vector<TaskID> dependents;
};
```

The sleeping pool keeps

- `launches_`: map from `TaskID` to the launch record,
- `ready_`: FIFO deque of `TaskItem {launch, task_index}` for all tasks whose
  launch has no unsatisfied dependencies,
- `outstandingLaunches_`: number of launches that have been submitted but not
  yet completed.

### Submitting a launch

`runAsyncWithDeps()` allocates the record and, for every dependency that is
still running, increments `pending_deps` and appends the new launch's id to the
dependency's `dependents` list. If `pending_deps == 0`, the launch is scheduled
immediately. The method returns the new `TaskID`.

A dependency that has **already completed** contributes nothing to
`pending_deps`. This is important: a later launch may be submitted after its
dependency finished, and without this check it would wait forever for a
completion notification that has already been delivered.

### Executing tasks

A worker pops one `TaskItem` from `ready_`, releases the lock, runs
`runTask(task_index, num_total_tasks)`, and reacquires the lock. When
`tasks_remaining` reaches zero, the launch is complete:

1. mark it `complete`,
2. decrement `outstandingLaunches_`,
3. for each dependent, decrement `pending_deps`; when it reaches zero, enqueue
   all of that launch's tasks and wake the pool,
4. if `outstandingLaunches_ == 0`, notify `doneCV_`.

### `sync()`

`sync()` waits on `doneCV_` until `outstandingLaunches_ == 0`, i.e. until every
launch submitted so far (and therefore every transitively dependent launch)
has finished.

`run()` is implemented as `runAsyncWithDeps(..., {})` followed by `sync()`.
The serial, spawn, and spinning systems run launches synchronously and return
a fresh id, which is a valid (if not parallel) implementation of the interface.

## Custom test

`tests/tests.h` contains `YourTask` and `yourTest`. `YourTask` adds a constant
to a contiguous slice of an integer array; `yourTest` launches
`num_bulk_task_launches` such increments, chaining each launch to the previous
one with `runAsyncWithDeps`, and then calls `sync()`. The expected result is
that every array element equals the number of launches. `yourTestSync` and
`yourTestAsync` are registered in `tests/main.cpp` as `your_test_sync` and
`your_test_async`.

## Building and running

```sh
cd part_a && make
./runtasks -n 8 super_light

cd ../part_b && make
./runtasks -n 8 simple_run_deps_test
./runtasks -n 8 your_test_async
```

Representative `part_a` result on a 4-thread run (`super_light`, lower is
better):

| Implementation | Time (ms) |
|---|---:|
| Serial | 46.99 |
| Parallel + Always Spawn | 81.49 |
| Parallel + Thread Pool + Spin | 9.11 |
| Parallel + Thread Pool + Sleep | 60.13 |

The spawn version loses to serial because thread creation dominates this tiny
workload. The spinning pool is fastest here because it avoids both thread
creation and condition-variable wake-ups. The sleeping pool pays a wake-up cost
for each of the very small tasks. For the larger tests the sleeping pool
matches or beats the spinning pool while using no CPU when idle, which is why
it is the recommended implementation.

Part B's dependency tests (`simple_run_deps_test`, `strict_diamond_deps_async`,
`strict_graph_deps_*_async`, `your_test_async`) pass, and the asynchronous
versions expose the available parallelism across independent launches.
