#include <rclcpp/rclcpp.hpp>
#include <thread>
#include <pthread.h>
#include <map>
#include <memory>
#include <sstream>
#include <optional>
#include <stdexcept>
#include <rclcpp_components/component_manager.hpp>
#include <class_loader/class_loader.hpp>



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
ContainerConfig parse_config(const rclcpp::Node::SharedPtr& node) {
    ContainerConfig config;

    if (node->has_parameter("process_cpu_ids")) {
        const auto values = node->get_parameter("process_cpu_ids").as_integer_array();
        config.process_cpu_ids = std::vector<int64_t>(values.begin(), values.end());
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
            executor.executor_type = (param.as_string() == "multithreaded")
                ? ExecutorType::Multithreaded
                : ExecutorType::Singlethreaded;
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
            } else {
                RCLCPP_ERROR(node->get_logger(), "Unknown node property: %s", prop.c_str());
                throw std::runtime_error("Unknown node property");
            }
        } else {
            RCLCPP_ERROR(node->get_logger(), "Invalid executor parameter key: %s", key.c_str());
            throw std::runtime_error("Invalid executor parameter key");
        }
    }

    for (auto& [executor_name, executor] : executors) {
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

std::vector<int> to_int_vector(const std::vector<int64_t>& values) {
    return std::vector<int>(values.begin(), values.end());
}

void pin_thread(std::thread &t, const std::vector<int>& cpu_ids) {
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

void pin_thread(std::thread &t, int cpu_id) {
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

rclcpp_components::NodeInstanceWrapper create_node_instance(
    const std::string& library_name,
    const std::string& class_name,
    const std::optional<std::string>& node_name,
    const std::optional<std::string>& node_namespace) {
    std::unique_ptr<class_loader::ClassLoader> loader;
    try {
        loader = std::make_unique<class_loader::ClassLoader>(library_name);
    } catch (const std::exception& e) {
        RCLCPP_ERROR(rclcpp::get_logger("sloth_core_container"), "Failed to load library '%s': %s", library_name.c_str(), e.what());
        throw;
    }

    std::shared_ptr<rclcpp_components::NodeFactory> factory;
    try {
        factory = loader->createInstance<rclcpp_components::NodeFactory>(class_name);
    } catch (const std::exception& e) {
        RCLCPP_ERROR(rclcpp::get_logger("sloth_core_container"), "Failed to create instance of class '%s' from library '%s': %s", class_name.c_str(), library_name.c_str(), e.what());
        throw;
    }

    rclcpp::NodeOptions options;
    options.use_intra_process_comms(true);

    // remap the node name/namespace the same way rclcpp_components::ComponentManager does
    std::vector<std::string> remap_args;
    if (node_name.has_value()) {
        remap_args.insert(remap_args.end(), {"--ros-args", "-r", "__node:=" + node_name.value()});
    }
    if (node_namespace.has_value()) {
        remap_args.insert(remap_args.end(), {"--ros-args", "-r", "__ns:=" + node_namespace.value()});
    }
    if (!remap_args.empty()) {
        options.arguments(remap_args);
    }

    return factory->create_node_instance(options);
}

int main(int argc, char ** argv) {
    rclcpp::init(argc, argv);

    auto config_node = std::make_shared<rclcpp::Node>(
        "sloth_core_container",
        rclcpp::NodeOptions()
            .allow_undeclared_parameters(true)
            .automatically_declare_parameters_from_overrides(true));

    const ContainerConfig config = parse_config(config_node);
    config_node.reset(); // only needed to read the configuration, never added to an executor

    if (config.process_cpu_ids.has_value()) {
        pin_process(to_int_vector(config.process_cpu_ids.value()));
    }

    // Load every node instance up front, grouped per executor, so a missing library or
    // plugin class aborts the whole container before any executor/node is started.
    std::vector<std::vector<rclcpp_components::NodeInstanceWrapper>> executor_node_instances;
    executor_node_instances.reserve(config.executors.size());
    try {
        for (const auto& executor_config : config.executors) {
            std::vector<rclcpp_components::NodeInstanceWrapper> instances;
            instances.reserve(executor_config.nodes.size());
            for (const auto& node_cfg : executor_config.nodes) {
                instances.push_back(create_node_instance(node_cfg.library_name, node_cfg.class_name, node_cfg.node_name, node_cfg.node_namespace));
            }
            executor_node_instances.push_back(std::move(instances));
        }
    } catch (const std::exception&) {
        rclcpp::shutdown();
        return 1;
    }

    std::vector<std::thread> executor_threads;

    for (size_t i = 0; i < config.executors.size(); ++i) {
        const auto& executor_config = config.executors[i];
        auto& instances = executor_node_instances[i];

        rclcpp::Executor* executor;
        if (executor_config.executor_type == ExecutorType::Multithreaded) {
            executor = new rclcpp::executors::MultiThreadedExecutor(rclcpp::ExecutorOptions());
        } else {
            executor = new rclcpp::executors::SingleThreadedExecutor(rclcpp::ExecutorOptions());
        }

        for (size_t j = 0; j < instances.size(); ++j) {
            const auto& node_cfg = executor_config.nodes[j];
            executor->add_node(instances[j].get_node_base_interface(), true);
            RCLCPP_INFO(rclcpp::get_logger("sloth_core_container"), "Added node %s from library %s to executor", node_cfg.class_name.c_str(), node_cfg.library_name.c_str());
        }

        std::thread& t = executor_threads.emplace_back([executor]() { sleep(1); executor->spin(); });

        if (executor_config.cpu_ids.has_value()) {
            pin_thread(t, to_int_vector(executor_config.cpu_ids.value()));
        }
    }

    // wait for all executor threads to finish
    for (auto& t : executor_threads) {
        t.join();
    }

    rclcpp::shutdown();
    return 0;
}
