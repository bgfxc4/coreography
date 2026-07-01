#pragma once

#include <rclcpp/rclcpp.hpp>
#include <optional>
#include <string>
#include <vector>

enum class ExecutorType {
    Singlethreaded,
    Multithreaded,
};

struct NodeConfig {
    std::string library_name;
    std::string class_name;
    std::optional<std::string> node_name;
    std::optional<std::string> node_namespace;
};

struct ExecutorConfig {
    std::string name;
    std::vector<NodeConfig> nodes;
    std::optional<std::vector<int64_t>> cpu_ids;
    ExecutorType executor_type = ExecutorType::Singlethreaded;
};

struct ContainerConfig {
    std::optional<std::vector<int64_t>> process_cpu_ids;
    std::vector<ExecutorConfig> executors;
};

// Parse a flat map of parameter key -> rclcpp::Parameter into a ContainerConfig.
// Expected keys (relative to node "sloth_core_container", see config/sloth_core_container.yaml):
//  - process_cpu_ids <optional, int array>
//  - executors.<executor>.cpu_ids <optional, int array>
//  - executors.<executor>.executor_type <optional, string: "singlethreaded" | "multithreaded">
//  - executors.<executor>.nodes.<node>.library
//  - executors.<executor>.nodes.<node>.plugin
//  - executors.<executor>.nodes.<node>.name <optional, ROS node name>
//  - executors.<executor>.nodes.<node>.namespace <optional, ROS node namespace>
ContainerConfig parse_config(const rclcpp::Node::SharedPtr& node);
