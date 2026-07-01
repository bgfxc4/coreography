#include "doom/cpu_affinity.hpp"

#include <pthread.h>
#include <rclcpp/rclcpp.hpp>

std::vector<int> to_int_vector(const std::vector<int64_t>& values) {
    return std::vector<int>(values.begin(), values.end());
}

void pin_thread(std::thread& t, const std::vector<int>& cpu_ids) {
    cpu_set_t cpuset;
    CPU_ZERO(&cpuset);
    for (int cpu_id : cpu_ids) {
        CPU_SET(cpu_id, &cpuset);
    }

    int rc = pthread_setaffinity_np(t.native_handle(), sizeof(cpu_set_t), &cpuset);
    if (rc != 0) {
        RCLCPP_ERROR(rclcpp::get_logger("sloth_core_container"), "Error calling pthread_setaffinity_np: %d", rc);
    }
}

void pin_thread(std::thread& t, int cpu_id) {
    pin_thread(t, std::vector<int>{cpu_id});
}

void pin_process(std::vector<int> cpu_ids) {
    cpu_set_t cpuset;
    CPU_ZERO(&cpuset);
    for (int cpu_id : cpu_ids) {
        CPU_SET(cpu_id, &cpuset);
    }

    int rc = sched_setaffinity(0, sizeof(cpu_set_t), &cpuset);
    if (rc != 0) {
        RCLCPP_ERROR(rclcpp::get_logger("sloth_core_container"), "Error calling sched_setaffinity: %d", rc);
    }
}

void pin_process(int cpu_id) {
    pin_process(std::vector<int>{cpu_id});
}

void set_thread_name(std::thread& t, const std::string& name) {
    const std::string truncated = name.substr(0, 15);
    int rc = pthread_setname_np(t.native_handle(), truncated.c_str());
    if (rc != 0) {
        RCLCPP_ERROR(rclcpp::get_logger("sloth_core_container"), "Error calling pthread_setname_np: %d", rc);
    }
}
