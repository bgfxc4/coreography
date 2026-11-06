#pragma once

#include <optional>
#include <string>

#include <rclcpp_components/component_manager.hpp>

// Loads `library_name` and instantiates `class_name` from it as an rclcpp_components node.
// Throws std::exception (after logging an RCLCPP_ERROR) if the library or class cannot be loaded.
rclcpp_components::NodeInstanceWrapper create_node_instance(
    const std::string& library_name,
    const std::string& class_name,
    const std::optional<std::string>& node_name,
    const std::optional<std::string>& node_namespace,
    bool use_intra_process_comms);
