#ifndef _TASKSYS_H
#define _TASKSYS_H

#include <condition_variable>
#include <deque>
#include <memory>
#include <mutex>
#include <thread>
#include <unordered_map>
#include <vector>

#include "itasksys.h"

/*
 * A bulk task launch submitted through runAsyncWithDeps().
 */
struct BulkLaunch {
    TaskID id;
    IRunnable* runnable;
    int num_total_tasks;
    int tasks_remaining;
    int pending_deps;
    bool complete;
    std::vector<TaskID> dependents;
};

/*
 * A single task belonging to a ready bulk launch.
 */
struct TaskItem {
    std::shared_ptr<BulkLaunch> launch;
    int task_index;
};

/*
 * TaskSystemSerial: This class is the student's implementation of a
 * serial task execution engine.  See definition of ITaskSystem in
 * itasksys.h for documentation of the ITaskSystem interface.
 */
class TaskSystemSerial: public ITaskSystem {
    public:
        TaskSystemSerial(int num_threads);
        ~TaskSystemSerial();
        const char* name();
        void run(IRunnable* runnable, int num_total_tasks);
        TaskID runAsyncWithDeps(IRunnable* runnable, int num_total_tasks,
                                const std::vector<TaskID>& deps);
        void sync();

    private:
        TaskID nextTaskId_;
};

/*
 * TaskSystemParallelSpawn: This class is the student's implementation of a
 * parallel task execution engine that spawns threads in every run()
 * call.  See definition of ITaskSystem in itasksys.h for documentation
 * of the ITaskSystem interface.
 */
class TaskSystemParallelSpawn: public ITaskSystem {
    public:
        TaskSystemParallelSpawn(int num_threads);
        ~TaskSystemParallelSpawn();
        const char* name();
        void run(IRunnable* runnable, int num_total_tasks);
        TaskID runAsyncWithDeps(IRunnable* runnable, int num_total_tasks,
                                const std::vector<TaskID>& deps);
        void sync();

    private:
        int numThreads_;
        TaskID nextTaskId_;
};

/*
 * TaskSystemParallelThreadPoolSpinning: This class is the student's
 * implementation of a parallel task execution engine that uses a
 * thread pool. See definition of ITaskSystem in itasksys.h for
 * documentation of the ITaskSystem interface.
 */
class TaskSystemParallelThreadPoolSpinning: public ITaskSystem {
    public:
        TaskSystemParallelThreadPoolSpinning(int num_threads);
        ~TaskSystemParallelThreadPoolSpinning();
        const char* name();
        void run(IRunnable* runnable, int num_total_tasks);
        TaskID runAsyncWithDeps(IRunnable* runnable, int num_total_tasks,
                                const std::vector<TaskID>& deps);
        void sync();

    private:
        int numThreads_;
        TaskID nextTaskId_;
};

/*
 * TaskSystemParallelThreadPoolSleeping: This class is the student's
 * optimized implementation of a parallel task execution engine that uses
 * a thread pool. See definition of ITaskSystem in
 * itasksys.h for documentation of the ITaskSystem interface.
 */
class TaskSystemParallelThreadPoolSleeping: public ITaskSystem {
    public:
        TaskSystemParallelThreadPoolSleeping(int num_threads);
        ~TaskSystemParallelThreadPoolSleeping();
        const char* name();
        void run(IRunnable* runnable, int num_total_tasks);
        TaskID runAsyncWithDeps(IRunnable* runnable, int num_total_tasks,
                                const std::vector<TaskID>& deps);
        void sync();

    private:
        void workerLoop();
        void scheduleLocked(const std::shared_ptr<BulkLaunch>& launch);
        void completeLaunchLocked(const std::shared_ptr<BulkLaunch>& launch);

        int numThreads_;
        std::vector<std::thread> workers_;

        std::mutex mutex_;
        std::condition_variable workCV_;
        std::condition_variable doneCV_;
        bool shutdown_;

        std::deque<TaskItem> ready_;
        std::unordered_map<TaskID, std::shared_ptr<BulkLaunch>> launches_;
        TaskID nextId_;
        int outstandingLaunches_;
};

#endif
