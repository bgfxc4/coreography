#pragma once

#include <chrono>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

#include <sys/types.h>

#include <diagnostic_msgs/msg/diagnostic_array.hpp>

// The executor a thread belongs to, and the node that started it. node is empty for the
// executor's own threads, which run the callbacks of all of its nodes.
struct ThreadOwner {
    std::string executor;
    std::string node;
};

// Filled in by main while it constructs the nodes and starts the executors, read by the
// monitor from the diagnostics thread.
class ThreadOwners {
public:
    void set(pid_t tid, ThreadOwner owner);
    std::optional<ThreadOwner> get(pid_t tid) const;

private:
    mutable std::mutex mutex_;
    std::unordered_map<pid_t, ThreadOwner> owners_;
};

struct ExecutorInfo {
    std::string name;
    std::string cpu_ids; // e.g. "9", or "process" without cpu_ids
};

// Samples per-thread CPU affinity/usage for a process from /proc/<pid>/task, i.e. the same
// information shown by `ps -eLo pid,tid,psr,pcpu,comm` for that pid, and turns it into one
// diagnostic_msgs::msg::DiagnosticStatus per thread (values: pid, tid, cpu_core, cpus_allowed,
// cpu_usage_percent, and executor/node if the thread belongs to one), plus one per executor
// named "executor <name>" (values: cpu_ids, cpu_usage_percent).
//
// A thread belongs to
//  - an executor (only executor set): the executor's own threads, running its nodes' callbacks
//  - a node (executor and node set): a thread the node started in its constructor (CAN
//    threads, a driver, ...)
//  - nothing: the middleware's threads (dds.*) and the container's own (main, diagnostics, ...)
// An executor's cpu_usage_percent is the sum of both kinds.
class ThreadCpuMonitor {
public:
    ThreadCpuMonitor(std::vector<ExecutorInfo> executors, std::shared_ptr<const ThreadOwners> owners);

    diagnostic_msgs::msg::DiagnosticArray sample(pid_t pid);

private:
    struct Sample {
        long long ticks;
        std::chrono::steady_clock::time_point time;
    };

    std::vector<ExecutorInfo> executors_;
    std::shared_ptr<const ThreadOwners> owners_;
    // thread name (truncated to 15 characters like the OS does) -> executor. Threads an executor
    // thread starts later, e.g. the EventsExecutor's timer thread, inherit its name.
    std::unordered_map<std::string, std::string> executor_by_thread_name_;
    std::unordered_map<int, Sample> previous_;
};
