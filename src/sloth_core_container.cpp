#include <rclcpp/rclcpp.hpp>
#include <algorithm>
#include <thread>
#include <unistd.h>
#include <cstdlib>
#include <memory>
#include <string>

#include <rclcpp/experimental/executors/events_executor/events_executor.hpp>
#include <rclcpp_components/component_manager.hpp>
#include <diagnostic_msgs/msg/diagnostic_array.hpp>

#include "doom/container_config.hpp"
#include "doom/cpu_affinity.hpp"
#include "doom/node_loader.hpp"
#include "doom/thread_cpu_monitor.hpp"

int main(int argc, char ** argv) {
    // On a crash backward_ros (pulled in by some of the nodes) resolves the stack trace with
    // libdw, which tries to download missing debug info from these servers first. Ubuntu sets
    // them in every login shell, and without network that never returns, the crashed process
    // just hangs instead of printing its stack trace and exiting.
    unsetenv("DEBUGINFOD_URLS");

    rclcpp::init(argc, argv);

    auto config_node = std::make_shared<rclcpp::Node>(
        "sloth_core_container",
        rclcpp::NodeOptions()
            .allow_undeclared_parameters(true)
            .automatically_declare_parameters_from_overrides(true));

    ContainerConfig config;
    try {
        config = parse_config(config_node);
    } catch (const std::exception& e) {
        // e.g. a parameter of the wrong type (use_intra_process_comms: "true" instead of true)
        RCLCPP_ERROR(rclcpp::get_logger("sloth_core_container"), "Invalid config, shutting down: %s", e.what());
        rclcpp::shutdown();
        return 1;
    }

    if (config.process_cpu_ids.has_value()) {
        pin_process(to_int_vector(config.process_cpu_ids.value()));
    }
    const std::vector<int> process_cpus = current_thread_cpus();

    // Load every node instance up front, grouped per executor, so a missing library or
    // plugin class aborts the whole container before any executor/node is started.
    std::vector<std::vector<rclcpp_components::NodeInstanceWrapper>> executor_node_instances;
    executor_node_instances.reserve(config.executors.size());
    // Which executor/node each thread belongs to, for the diagnostics
    auto thread_owners = std::make_shared<ThreadOwners>();
    try {
        for (const auto& executor_config : config.executors) {
            if (executor_config.cpu_ids.has_value()) {
                // While nodes are being constructed, this thread runs on that executor's cpus,
                // so threads a node starts in its constructor inherit them instead of
                // ending up on process_cpu_ids.
                pin_current_thread(to_int_vector(executor_config.cpu_ids.value()));
            }
            std::vector<rclcpp_components::NodeInstanceWrapper> instances;
            instances.reserve(executor_config.nodes.size());
            for (const auto& node_cfg : executor_config.nodes) {
                // threads that show up during the constructor were started by this node
                const std::vector<pid_t> threads_before = list_thread_ids();
                instances.push_back(create_node_instance(node_cfg.library_name, node_cfg.class_name, node_cfg.node_name, node_cfg.node_namespace,
                                                         node_cfg.use_intra_process_comms.value_or(config.use_intra_process_comms)));
                for (pid_t tid : list_thread_ids()) {
                    if (std::find(threads_before.begin(), threads_before.end(), tid) == threads_before.end()) {
                        thread_owners->set(tid, {executor_config.name, node_cfg.node_name.value_or(node_cfg.class_name)});
                    }
                }
            }
            executor_node_instances.push_back(std::move(instances));
            pin_current_thread(process_cpus);
        }
    } catch (const std::exception& e) {
        RCLCPP_ERROR(rclcpp::get_logger("sloth_core_container"), "Failed to load nodes, shutting down: %s", e.what());
        rclcpp::shutdown();
        return 1;
    }

    // Only needed to read the configuration, never added to an executor. Kept alive until here
    // on purpose to keep the middleware's participant alive
    config_node.reset();

    // The middleware's threads were started with the first node and moved to process_cpu_ids
    // above, move the ones configured in dds_cpu_ids on from there.
    for (const auto& dds_thread : config.dds_threads) {
        pin_threads_by_name(dds_thread.name_prefix, to_int_vector(dds_thread.cpu_ids));
    }

    std::vector<std::thread> executor_threads;

    // Publish one diagnostic_msgs/DiagnosticStatus per thread of this process (mirroring
    // `ps -eLo pid,tid,psr,pcpu,comm`), so per-core placement/usage can be observed over ROS.
    auto diagnostics_node = std::make_shared<rclcpp::Node>("sloth_core_container_diagnostics");
    auto diagnostics_publisher = diagnostics_node->create_publisher<diagnostic_msgs::msg::DiagnosticArray>(
        "/diagnostics/sloth_core_container", 10);
    std::vector<ExecutorInfo> executor_infos;
    for (const auto& executor_config : config.executors) {
        ExecutorInfo info;
        info.name = executor_config.name;
        if (executor_config.cpu_ids.has_value()) {
            for (int64_t cpu : executor_config.cpu_ids.value()) {
                info.cpu_ids += (info.cpu_ids.empty() ? "" : ",") + std::to_string(cpu);
            }
        } else {
            info.cpu_ids = "process";
        }
        executor_infos.push_back(std::move(info));
    }
    auto cpu_monitor = std::make_shared<ThreadCpuMonitor>(std::move(executor_infos), thread_owners);
    const pid_t self_pid = getpid();
    auto diagnostics_timer = diagnostics_node->create_wall_timer(
        std::chrono::seconds(1),
        [diagnostics_publisher, cpu_monitor, diagnostics_node, self_pid]() {
            auto array = cpu_monitor->sample(self_pid);
            array.header.stamp = diagnostics_node->get_clock()->now();
            diagnostics_publisher->publish(array);
        });

    auto* diagnostics_executor = new rclcpp::executors::SingleThreadedExecutor(rclcpp::ExecutorOptions());
    diagnostics_executor->add_node(diagnostics_node);
    executor_threads.emplace_back([diagnostics_executor]() { diagnostics_executor->spin(); });

    for (size_t i = 0; i < config.executors.size(); ++i) {
        const auto& executor_config = config.executors[i];
        auto& instances = executor_node_instances[i];

        rclcpp::Executor* executor;
        if (executor_config.executor_type == ExecutorType::Multithreaded) {
            executor = new rclcpp::executors::MultiThreadedExecutor(rclcpp::ExecutorOptions());
        } else if (executor_config.executor_type == ExecutorType::Events) {
            // Its timer thread is started in spin(), so it inherits this executor's cpu_ids
            executor = new rclcpp::experimental::executors::EventsExecutor();
        } else {
            executor = new rclcpp::executors::SingleThreadedExecutor(rclcpp::ExecutorOptions());
        }

        for (size_t j = 0; j < instances.size(); ++j) {
            const auto& node_cfg = executor_config.nodes[j];
            executor->add_node(instances[j].get_node_base_interface(), true);
            RCLCPP_INFO(rclcpp::get_logger("sloth_core_container"), "Added node %s from library %s to executor %s (intra-process %s)",
                        node_cfg.class_name.c_str(), node_cfg.library_name.c_str(), executor_config.name.c_str(),
                        node_cfg.use_intra_process_comms.value_or(config.use_intra_process_comms) ? "on" : "off");
        }

        // An exception from a callback ends spin() and with it the process, say where it came from
        std::string node_names;
        for (const auto& node_cfg : executor_config.nodes) {
            node_names += (node_names.empty() ? "" : ", ") + node_cfg.node_name.value_or(node_cfg.class_name);
        }
        std::thread& t = executor_threads.emplace_back([executor, name = executor_config.name, node_names, thread_owners]() {
            thread_owners->set(gettid(), {name, ""});
            sleep(1);
            try {
                executor->spin();
            } catch (const std::exception& e) {
                RCLCPP_FATAL(rclcpp::get_logger("sloth_core_container"), "Executor %s (nodes: %s) crashed: %s", name.c_str(), node_names.c_str(), e.what());
                throw;
            }
        });
        set_thread_name(t, executor_config.name);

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
