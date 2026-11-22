#include "doom/cpu_affinity.hpp"

#include <cerrno>
#include <cstring>
#include <filesystem>
#include <fstream>

#include <pthread.h>
#include <sched.h>
#include <rclcpp/rclcpp.hpp>

namespace {

cpu_set_t to_cpu_set(const std::vector<int>& cpu_ids) {
    cpu_set_t cpuset;
    CPU_ZERO(&cpuset);
    for (int cpu_id : cpu_ids) {
        CPU_SET(cpu_id, &cpuset);
    }
    return cpuset;
}

} // namespace

std::vector<int> to_int_vector(const std::vector<int64_t>& values) {
    return std::vector<int>(values.begin(), values.end());
}

void pin_thread(std::thread& t, const std::vector<int>& cpu_ids) {
    const cpu_set_t cpuset = to_cpu_set(cpu_ids);

    int rc = pthread_setaffinity_np(t.native_handle(), sizeof(cpu_set_t), &cpuset);
    if (rc != 0) {
        RCLCPP_ERROR(rclcpp::get_logger("sloth_core_container"), "Error calling pthread_setaffinity_np: %d", rc);
    }
}

void pin_thread(std::thread& t, int cpu_id) {
    pin_thread(t, std::vector<int>{cpu_id});
}

bool pin_thread_id(pid_t tid, const std::vector<int>& cpu_ids) {
    const cpu_set_t cpuset = to_cpu_set(cpu_ids);

    if (sched_setaffinity(tid, sizeof(cpu_set_t), &cpuset) != 0) {
        // a thread exiting between listing and pinning it is harmless, hence ESRCH is ignored
        if (errno != ESRCH) {
            RCLCPP_ERROR(rclcpp::get_logger("sloth_core_container"), "Error calling sched_setaffinity for tid %d: %s", tid, std::strerror(errno));
        }
        return false;
    }
    return true;
}

void pin_process(std::vector<int> cpu_ids) {
    // Pin all threads of the current process
    for (const auto& task : std::filesystem::directory_iterator("/proc/self/task")) {
        pin_thread_id(std::stoi(task.path().filename().string()), cpu_ids);
    }
}

void pin_threads_by_name(const std::string& name_prefix, const std::vector<int>& cpu_ids) {
    for (const auto& task : std::filesystem::directory_iterator("/proc/self/task")) {
        std::string name;
        std::getline(std::ifstream(task.path() / "comm"), name);
        if (name.rfind(name_prefix, 0) == 0) {
            pin_thread_id(std::stoi(task.path().filename().string()), cpu_ids);
        }
    }
}

void pin_process(int cpu_id) {
    pin_process(std::vector<int>{cpu_id});
}

std::vector<pid_t> list_thread_ids() {
    std::vector<pid_t> tids;
    for (const auto& task : std::filesystem::directory_iterator("/proc/self/task")) {
        tids.push_back(std::stoi(task.path().filename().string()));
    }
    return tids;
}

void pin_current_thread(const std::vector<int>& cpu_ids) {
    const cpu_set_t cpuset = to_cpu_set(cpu_ids);

    if (sched_setaffinity(0, sizeof(cpu_set_t), &cpuset) != 0) {
        RCLCPP_ERROR(rclcpp::get_logger("sloth_core_container"), "Error calling sched_setaffinity: %s", std::strerror(errno));
    }
}

std::vector<int> current_thread_cpus() {
    cpu_set_t cpuset;
    CPU_ZERO(&cpuset);
    std::vector<int> cpu_ids;
    if (sched_getaffinity(0, sizeof(cpu_set_t), &cpuset) != 0) {
        RCLCPP_ERROR(rclcpp::get_logger("sloth_core_container"), "Error calling sched_getaffinity: %s", std::strerror(errno));
        return cpu_ids;
    }
    for (int cpu_id = 0; cpu_id < CPU_SETSIZE; ++cpu_id) {
        if (CPU_ISSET(cpu_id, &cpuset)) {
            cpu_ids.push_back(cpu_id);
        }
    }
    return cpu_ids;
}

void set_thread_name(std::thread& t, const std::string& name) {
    const std::string truncated = name.substr(0, 15);
    int rc = pthread_setname_np(t.native_handle(), truncated.c_str());
    if (rc != 0) {
        RCLCPP_ERROR(rclcpp::get_logger("sloth_core_container"), "Error calling pthread_setname_np: %d", rc);
    }
}
