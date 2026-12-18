#include "coreography/container_config.hpp"

#include <map>
#include <sstream>
#include <stdexcept>

ContainerConfig parse_config(const rclcpp::Node::SharedPtr& node) {
    ContainerConfig config;

    if (node->has_parameter("process_cpu_ids")) {
        const auto values = node->get_parameter("process_cpu_ids").as_integer_array();
        config.process_cpu_ids = std::vector<int64_t>(values.begin(), values.end());
    }

    if (node->has_parameter("use_intra_process_comms")) {
        config.use_intra_process_comms = node->get_parameter("use_intra_process_comms").as_bool();
    }

    std::map<std::string, rclcpp::Parameter> executors_param;
    node->get_parameters("executors", executors_param);

    std::map<std::string, ExecutorConfig> executors;
    std::map<std::string, std::map<std::string, NodeConfig>> executor_nodes;

    for (const auto& [key, param] : executors_param) {
        std::vector<std::string> tok;
        std::istringstream iss(key);
        std::string part;
        while (std::getline(iss, part, '.')) {
            tok.push_back(part);
        }

        if (tok.size() < 2) {
            RCLCPP_ERROR(node->get_logger(), "Invalid executor parameter key: %s", key.c_str());
            throw std::runtime_error("Invalid executor parameter key");
        }

        const std::string& executor_name = tok[0];
        ExecutorConfig& executor = executors[executor_name]; // ensure the executor exists even if only nodes are set

        if (tok.size() == 2 && tok[1] == "cpu_ids") {
            const auto values = param.as_integer_array();
            executor.cpu_ids = std::vector<int64_t>(values.begin(), values.end());
        } else if (tok.size() == 2 && tok[1] == "executor_type") {
            const std::string type = param.as_string();
            if (type == "singlethreaded") {
                executor.executor_type = ExecutorType::Singlethreaded;
            } else if (type == "multithreaded") {
                executor.executor_type = ExecutorType::Multithreaded;
            } else if (type == "events") {
                executor.executor_type = ExecutorType::Events;
            } else {
                RCLCPP_ERROR(node->get_logger(), "Unknown executor_type '%s' for executor '%s', expected singlethreaded, multithreaded or events", type.c_str(), executor_name.c_str());
                throw std::runtime_error("Unknown executor_type");
            }
        } else if (tok.size() == 4 && tok[1] == "nodes") {
            const std::string& node_key = tok[2];
            const std::string& prop = tok[3];
            NodeConfig& node_cfg = executor_nodes[executor_name][node_key];

            if (prop == "library") {
                node_cfg.library_name = param.as_string();
            } else if (prop == "plugin") {
                node_cfg.class_name = param.as_string();
            } else if (prop == "name") {
                node_cfg.node_name = param.as_string();
            } else if (prop == "namespace") {
                node_cfg.node_namespace = param.as_string();
            } else if (prop == "use_intra_process_comms") {
                node_cfg.use_intra_process_comms = param.as_bool();
            } else {
                RCLCPP_ERROR(node->get_logger(), "Unknown node property: %s", prop.c_str());
                throw std::runtime_error("Unknown node property");
            }
        } else {
            RCLCPP_ERROR(node->get_logger(), "Invalid executor parameter key: %s", key.c_str());
            throw std::runtime_error("Invalid executor parameter key");
        }
    }

    // Fast DDS names its threads dds.<kind>.<port or index>
    const std::map<std::string, std::string> dds_thread_prefixes = {
        {"shm", "dds.shm."},
        {"udp", "dds.udp."},
        {"events", "dds.ev."},
        {"async", "dds.asyn."},
    };
    std::map<std::string, rclcpp::Parameter> dds_param;
    node->get_parameters("dds_cpu_ids", dds_param);
    for (const auto& [kind, param] : dds_param) {
        const auto prefix = dds_thread_prefixes.find(kind);
        if (prefix == dds_thread_prefixes.end()) {
            RCLCPP_ERROR(node->get_logger(), "Unknown dds_cpu_ids entry '%s', expected shm, udp, events or async", kind.c_str());
            throw std::runtime_error("Unknown dds_cpu_ids entry");
        }
        const auto values = param.as_integer_array();
        config.dds_threads.push_back({prefix->second, std::vector<int64_t>(values.begin(), values.end())});
    }

    for (auto& [executor_name, executor] : executors) {
        executor.name = executor_name;
        auto it = executor_nodes.find(executor_name);
        if (it != executor_nodes.end()) {
            for (auto& [node_key, node_cfg] : it->second) {
                if (node_cfg.library_name.empty() || node_cfg.class_name.empty()) {
                    RCLCPP_ERROR(node->get_logger(), "Node '%s' in executor '%s' is missing 'library' or 'plugin'", node_key.c_str(), executor_name.c_str());
                    throw std::runtime_error("Incomplete node configuration");
                }
                executor.nodes.push_back(std::move(node_cfg));
            }
        }
        config.executors.push_back(std::move(executor));
    }

    return config;
}
