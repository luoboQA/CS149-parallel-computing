#include "tasksys.h"

#include <algorithm>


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
    nextTaskId_ = 0;
}

TaskSystemSerial::~TaskSystemSerial() {}

void TaskSystemSerial::run(IRunnable* runnable, int num_total_tasks) {
    for (int i = 0; i < num_total_tasks; i++) {
        runnable->runTask(i, num_total_tasks);
    }
}

TaskID TaskSystemSerial::runAsyncWithDeps(IRunnable* runnable, int num_total_tasks,
                                          const std::vector<TaskID>& deps) {
    for (int i = 0; i < num_total_tasks; i++) {
        runnable->runTask(i, num_total_tasks);
    }

    return nextTaskId_++;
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
    // NOTE: CS149 students are not expected to implement TaskSystemParallelSpawn in Part B.
    numThreads_ = std::max(1, num_threads);
    nextTaskId_ = 0;
}

TaskSystemParallelSpawn::~TaskSystemParallelSpawn() {}

void TaskSystemParallelSpawn::run(IRunnable* runnable, int num_total_tasks) {
    // NOTE: CS149 students are not expected to implement TaskSystemParallelSpawn in Part B.
    for (int i = 0; i < num_total_tasks; i++) {
        runnable->runTask(i, num_total_tasks);
    }
}

TaskID TaskSystemParallelSpawn::runAsyncWithDeps(IRunnable* runnable, int num_total_tasks,
                                                 const std::vector<TaskID>& deps) {
    // NOTE: CS149 students are not expected to implement TaskSystemParallelSpawn in Part B.
    for (int i = 0; i < num_total_tasks; i++) {
        runnable->runTask(i, num_total_tasks);
    }

    return nextTaskId_++;
}

void TaskSystemParallelSpawn::sync() {
    // NOTE: CS149 students are not expected to implement TaskSystemParallelSpawn in Part B.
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

TaskSystemParallelThreadPoolSpinning::TaskSystemParallelThreadPoolSpinning(int num_threads): ITaskSystem(num_threads) {
    // NOTE: CS149 students are not expected to implement TaskSystemParallelThreadPoolSpinning in Part B.
    numThreads_ = std::max(1, num_threads);
    nextTaskId_ = 0;
}

TaskSystemParallelThreadPoolSpinning::~TaskSystemParallelThreadPoolSpinning() {}

void TaskSystemParallelThreadPoolSpinning::run(IRunnable* runnable, int num_total_tasks) {
    // NOTE: CS149 students are not expected to implement TaskSystemParallelThreadPoolSpinning in Part B.
    for (int i = 0; i < num_total_tasks; i++) {
        runnable->runTask(i, num_total_tasks);
    }
}

TaskID TaskSystemParallelThreadPoolSpinning::runAsyncWithDeps(IRunnable* runnable, int num_total_tasks,
                                                              const std::vector<TaskID>& deps) {
    // NOTE: CS149 students are not expected to implement TaskSystemParallelThreadPoolSpinning in Part B.
    for (int i = 0; i < num_total_tasks; i++) {
        runnable->runTask(i, num_total_tasks);
    }

    return nextTaskId_++;
}

void TaskSystemParallelThreadPoolSpinning::sync() {
    // NOTE: CS149 students are not expected to implement TaskSystemParallelThreadPoolSpinning in Part B.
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
    : ITaskSystem(num_threads), shutdown_(false), nextId_(0), outstandingLaunches_(0) {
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

void TaskSystemParallelThreadPoolSleeping::scheduleLocked(
        const std::shared_ptr<BulkLaunch>& launch) {
    if (launch->num_total_tasks == 0) {
        completeLaunchLocked(launch);
        return;
    }

    for (int i = 0; i < launch->num_total_tasks; i++) {
        ready_.push_back(TaskItem{launch, i});
    }
    workCV_.notify_all();
}

void TaskSystemParallelThreadPoolSleeping::completeLaunchLocked(
        const std::shared_ptr<BulkLaunch>& launch) {
    launch->complete = true;
    outstandingLaunches_--;

    // Any launch that depended on this one may now have all of its
    // dependencies satisfied.
    for (TaskID dependentId : launch->dependents) {
        auto it = launches_.find(dependentId);
        if (it != launches_.end()) {
            if (--it->second->pending_deps == 0) {
                scheduleLocked(it->second);
            }
        }
    }

    if (outstandingLaunches_ == 0) {
        doneCV_.notify_all();
    }
}

void TaskSystemParallelThreadPoolSleeping::workerLoop() {
    while (true) {
        std::unique_lock<std::mutex> lock(mutex_);
        workCV_.wait(lock, [this] {
            return shutdown_ || !ready_.empty();
        });

        if (shutdown_) {
            return;
        }

        TaskItem item = ready_.front();
        ready_.pop_front();
        lock.unlock();

        item.launch->runnable->runTask(item.task_index,
                                       item.launch->num_total_tasks);

        lock.lock();
        if (--item.launch->tasks_remaining == 0) {
            completeLaunchLocked(item.launch);
        }
    }
}

void TaskSystemParallelThreadPoolSleeping::run(IRunnable* runnable, int num_total_tasks) {
    // A synchronous launch is simply an asynchronous launch followed by a
    // barrier.  The assignment guarantees that programs use either run() or
    // runAsyncWithDeps(), not a mix.
    runAsyncWithDeps(runnable, num_total_tasks, std::vector<TaskID>());
    sync();
}

TaskID TaskSystemParallelThreadPoolSleeping::runAsyncWithDeps(
        IRunnable* runnable, int num_total_tasks,
        const std::vector<TaskID>& deps) {
    std::unique_lock<std::mutex> lock(mutex_);

    auto launch = std::make_shared<BulkLaunch>();
    launch->id = nextId_++;
    launch->runnable = runnable;
    launch->num_total_tasks = num_total_tasks;
    launch->tasks_remaining = num_total_tasks;
    launch->pending_deps = 0;
    launch->complete = false;

    // Register this launch as a dependent of each of its inputs.  A
    // dependency that has already finished contributes nothing to the
    // pending count; otherwise the new launch could wait forever for a
    // completion notification that has already been delivered.
    for (TaskID dep : deps) {
        auto it = launches_.find(dep);
        if (it != launches_.end() && !it->second->complete) {
            launch->pending_deps++;
            it->second->dependents.push_back(launch->id);
        }
    }

    launches_[launch->id] = launch;
    outstandingLaunches_++;

    if (launch->pending_deps == 0) {
        scheduleLocked(launch);
    }

    return launch->id;
}

void TaskSystemParallelThreadPoolSleeping::sync() {
    std::unique_lock<std::mutex> lock(mutex_);
    doneCV_.wait(lock, [this] {
        return outstandingLaunches_ == 0;
    });
}
