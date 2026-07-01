#pragma once

#include <chrono>
#include <unordered_map>

#include <sys/types.h>

#include <diagnostic_msgs/msg/diagnostic_array.hpp>

// Samples per-thread CPU affinity/usage for a process from /proc/<pid>/task, i.e. the same
// information shown by `ps -eLo pid,tid,psr,pcpu,comm` for that pid, and turns it into one
// diagnostic_msgs::msg::DiagnosticStatus per thread.
class ThreadCpuMonitor {
public:
    diagnostic_msgs::msg::DiagnosticArray sample(pid_t pid);

private:
    struct Sample {
        long long ticks;
        std::chrono::steady_clock::time_point time;
    };

    std::unordered_map<int, Sample> previous_;
};
