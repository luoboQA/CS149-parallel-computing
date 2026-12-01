#include "tasksys.h"

#include <algorithm>
#include <atomic>
#include <thread>
#include <vector>


IRunnable::~IRunnable() {}

ITaskSystem::ITaskSystem(int num_threads) {}
ITaskSystem::~ITaskSystem() {}

/*
 * ================================================================
 * Serial task system implementation
 * ================================================================
 */

const char* TaskSystemSerial::name() {
    return "Serial";
}

TaskSystemSerial::TaskSystemSerial(int num_threads): ITaskSystem(num_threads) {
}

TaskSystemSerial::~TaskSystemSerial() {}

void TaskSystemSerial::run(IRunnable* runnable, int num_total_tasks) {
    for (int i = 0; i < num_total_tasks; i++) {
        runnable->runTask(i, num_total_tasks);
    }
}

TaskID TaskSystemSerial::runAsyncWithDeps(IRunnable* runnable, int num_total_tasks,
                                          const std::vector<TaskID>& deps) {
    // Serial execution is already synchronous, so the async interface is
    // trivially satisfied.
    run(runnable, num_total_tasks);
    return 0;
}

void TaskSystemSerial::sync() {
    return;
}

/*
 * ================================================================
 * Parallel Task System Implementation
 * ================================================================
 */

const char* TaskSystemParallelSpawn::name() {
    return "Parallel + Always Spawn";
}

TaskSystemParallelSpawn::TaskSystemParallelSpawn(int num_threads): ITaskSystem(num_threads) {
    numThreads_ = std::max(1, num_threads);
    nextTaskId_ = 0;
}

TaskSystemParallelSpawn::~TaskSystemParallelSpawn() {}

void TaskSystemParallelSpawn::run(IRunnable* runnable, int num_total_tasks) {
    if (num_total_tasks <= 0) {
        return;
    }

    // Dynamic assignment: each worker grabs the next available task with an
    // atomic counter.  This balances load even when tasks have different
    // costs.
    std::atomic<int> nextTask(0);

    auto worker = [&]() {
        while (true) {
            int task = nextTask.fetch_add(1);
            if (task >= num_total_tasks) {
                break;
            }
            runnable->runTask(task, num_total_tasks);
        }
    };

    int helperThreads = std::min(numThreads_, num_total_tasks) - 1;
    std::vector<std::thread> workers;
    workers.reserve(helperThreads);
    for (int i = 0; i < helperThreads; i++) {
        workers.emplace_back(worker);
    }

    // The calling thread participates as a worker too.
    worker();

    for (auto& t : workers) {
        t.join();
    }
}

TaskID TaskSystemParallelSpawn::runAsyncWithDeps(IRunnable* runnable, int num_total_tasks,
                                                 const std::vector<TaskID>& deps) {
    // Part A does not require a true asynchronous implementation.  Running
    // synchronously still satisfies all dependency constraints.
    run(runnable, num_total_tasks);
    return nextTaskId_++;
}

void TaskSystemParallelSpawn::sync() {
    return;
}

/*
 * ================================================================
 * Parallel Thread Pool Spinning Task System Implementation
 * ================================================================
 */

const char* TaskSystemParallelThreadPoolSpinning::name() {
    return "Parallel + Thread Pool + Spin";
}

TaskSystemParallelThreadPoolSpinning::TaskSystemParallelThreadPoolSpinning(int num_threads)
    : ITaskSystem(num_threads), shutdown_(false), workAvailable_(false),
      nextTask_(0), tasksCompleted_(0), runnable_(nullptr), numTotalTasks_(0),
      nextTaskId_(0) {
    numThreads_ = std::max(1, num_threads);
    workers_.reserve(numThreads_);
    for (int i = 0; i < numThreads_; i++) {
        workers_.emplace_back(&TaskSystemParallelThreadPoolSpinning::workerLoop, this);
    }
}

TaskSystemParallelThreadPoolSpinning::~TaskSystemParallelThreadPoolSpinning() {
    shutdown_.store(true);
    workAvailable_.store(false);
    for (auto& t : workers_) {
        if (t.joinable()) {
            t.join();
        }
    }
}

void TaskSystemParallelThreadPoolSpinning::workerLoop() {
    while (!shutdown_.load()) {
        if (!workAvailable_.load()) {
            // No bulk launch in flight.  Yield so we do not completely
            // monopolize the CPU while still reacting quickly.
            std::this_thread::yield();
            continue;
        }

        int task = nextTask_.fetch_add(1);
        if (task < numTotalTasks_) {
            runnable_->runTask(task, numTotalTasks_);
            if (tasksCompleted_.fetch_add(1) + 1 == numTotalTasks_) {
                workAvailable_.store(false);
            }
        } else {
            std::this_thread::yield();
        }
    }
}

void TaskSystemParallelThreadPoolSpinning::run(IRunnable* runnable, int num_total_tasks) {
    if (num_total_tasks <= 0) {
        return;
    }

    // Publish the new bulk launch.  All state is written before
    // workAvailable_ is set, and the atomics provide the necessary ordering.
    runnable_ = runnable;
    numTotalTasks_ = num_total_tasks;
    nextTask_.store(0);
    tasksCompleted_.store(0);
    workAvailable_.store(true);

    // The calling thread also performs tasks while it waits for completion.
    while (tasksCompleted_.load() < num_total_tasks) {
        int task = nextTask_.fetch_add(1);
        if (task < num_total_tasks) {
            runnable->runTask(task, num_total_tasks);
            tasksCompleted_.fetch_add(1);
        } else {
            std::this_thread::yield();
        }
    }

    workAvailable_.store(false);
}

TaskID TaskSystemParallelThreadPoolSpinning::runAsyncWithDeps(IRunnable* runnable, int num_total_tasks,
                                                              const std::vector<TaskID>& deps) {
    // Synchronous fallback for Part A.
    run(runnable, num_total_tasks);
    return nextTaskId_++;
}

void TaskSystemParallelThreadPoolSpinning::sync() {
    return;
}

/*
 * ================================================================
 * Parallel Thread Pool Sleeping Task System Implementation
 * ================================================================
 */

const char* TaskSystemParallelThreadPoolSleeping::name() {
    return "Parallel + Thread Pool + Sleep";
}

TaskSystemParallelThreadPoolSleeping::TaskSystemParallelThreadPoolSleeping(int num_threads)
    : ITaskSystem(num_threads), shutdown_(false), runnable_(nullptr),
      numTotalTasks_(0), nextTask_(0), tasksCompleted_(0), nextTaskId_(0) {
    numThreads_ = std::max(1, num_threads);
    workers_.reserve(numThreads_);
    for (int i = 0; i < numThreads_; i++) {
        workers_.emplace_back(&TaskSystemParallelThreadPoolSleeping::workerLoop, this);
    }
}

TaskSystemParallelThreadPoolSleeping::~TaskSystemParallelThreadPoolSleeping() {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        shutdown_ = true;
    }
    workCV_.notify_all();
    for (auto& t : workers_) {
        if (t.joinable()) {
            t.join();
        }
    }
}

void TaskSystemParallelThreadPoolSleeping::workerLoop() {
    while (true) {
        std::unique_lock<std::mutex> lock(mutex_);
        workCV_.wait(lock, [this] {
            return shutdown_ || nextTask_ < numTotalTasks_;
        });

        if (shutdown_) {
            return;
        }

        int task = nextTask_++;
        lock.unlock();

        runnable_->runTask(task, numTotalTasks_);

        lock.lock();
        tasksCompleted_++;
        if (tasksCompleted_ == numTotalTasks_) {
            doneCV_.notify_all();
        }
    }
}

void TaskSystemParallelThreadPoolSleeping::run(IRunnable* runnable, int num_total_tasks) {
    std::unique_lock<std::mutex> lock(mutex_);

    runnable_ = runnable;
    numTotalTasks_ = num_total_tasks;
    nextTask_ = 0;
    tasksCompleted_ = 0;

    workCV_.notify_all();

    // Sleep (rather than spin) until every task in this bulk launch is done.
    doneCV_.wait(lock, [this] {
        return tasksCompleted_ == numTotalTasks_;
    });
}

TaskID TaskSystemParallelThreadPoolSleeping::runAsyncWithDeps(IRunnable* runnable, int num_total_tasks,
                                                              const std::vector<TaskID>& deps) {
    // Synchronous fallback for Part A.
    run(runnable, num_total_tasks);
    return nextTaskId_++;
}

void TaskSystemParallelThreadPoolSleeping::sync() {
    return;
}
