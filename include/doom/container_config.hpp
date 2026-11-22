#pragma once

#include <rclcpp/rclcpp.hpp>
#include <optional>
#include <string>
#include <vector>

enum class ExecutorType {
    Singlethreaded,
    Multithreaded,
    Events,
};

struct NodeConfig {
    std::string library_name;
    std::string class_name;
    std::optional<std::string> node_name;
    std::optional<std::string> node_namespace;
    std::optional<bool> use_intra_process_comms;
};

struct ExecutorConfig {
    std::string name;
    std::vector<NodeConfig> nodes;
    std::optional<std::vector<int64_t>> cpu_ids;
    ExecutorType executor_type = ExecutorType::Singlethreaded;
};

// The middleware's (Fast DDS) threads that are moved off process_cpu_ids, by the prefix of
// their thread name, e.g. "dds.shm." -> [3]
struct DdsThreadConfig {
    std::string name_prefix;
    std::vector<int64_t> cpu_ids;
};

struct ContainerConfig {
    std::optional<std::vector<int64_t>> process_cpu_ids;
    bool use_intra_process_comms = false;
    std::vector<ExecutorConfig> executors;
    std::vector<DdsThreadConfig> dds_threads;
};

// Parse a flat map of parameter key -> rclcpp::Parameter into a ContainerConfig.
// Expected keys (relative to node "sloth_core_container", see README.md):
//  - process_cpu_ids <optional, int array>
//  - use_intra_process_comms <optional, bool, default false, default for every node>
//  - executors.<executor>.cpu_ids <optional, int array>
//  - executors.<executor>.executor_type <optional, string: "singlethreaded" | "multithreaded" | "events">
//  - executors.<executor>.nodes.<node>.library
//  - executors.<executor>.nodes.<node>.plugin
//  - executors.<executor>.nodes.<node>.name <optional, ROS node name>
//  - executors.<executor>.nodes.<node>.namespace <optional, ROS node namespace>
//  - executors.<executor>.nodes.<node>.use_intra_process_comms <optional, bool, overrides the container's>
//  - dds_cpu_ids.shm <optional, int array, dds.shm.* threads: receiving over shared memory>
//  - dds_cpu_ids.udp <optional, int array, dds.udp.* threads: receiving over UDP, incl. discovery>
//  - dds_cpu_ids.events <optional, int array, dds.ev.* threads: heartbeats, acks, timed events>
//  - dds_cpu_ids.async <optional, int array, dds.asyn.* threads: asynchronous sending>
ContainerConfig parse_config(const rclcpp::Node::SharedPtr& node);
